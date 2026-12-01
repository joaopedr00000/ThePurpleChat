#include "tls/https_get.h"
#include "console.h"
#include "media/download_policy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>  // strncasecmp
#include <unistd.h>  // close
#include <sys/socket.h>
#include <netdb.h>
#include <sys/time.h>
#include <stdarg.h>
#include <psp2/kernel/processmgr.h>

#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include "tls/ca_bundle.h"

static int bio_send(void *ctx, const unsigned char *b, size_t n)
{ int r = (int)send(*(int *)ctx, b, n, 0); return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r; }
static int bio_recv(void *ctx, unsigned char *b, size_t n)
{ int r = (int)recv(*(int *)ctx, b, n, 0); return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r; }

// Split "https://host[:port]/path" into host, port, path. Returns 0 on ok.
static int parse_url(const char *url, char *host, size_t hcap, char *port,
                     size_t pcap, char *path, size_t pathcap)
{
    if (strncasecmp(url, "https://", 8) != 0) return -1;
    const char *h = url + 8;
    const char *slash = strchr(h, '/');
    const char *colon = memchr(h, ':', slash ? (size_t)(slash - h) : strlen(h));
    size_t hlen = colon ? (size_t)(colon - h) : (slash ? (size_t)(slash - h) : strlen(h));
    if (hlen == 0 || hlen >= hcap) return -1;
    memcpy(host, h, hlen); host[hlen] = '\0';
    if (colon) { size_t pl = (slash ? (size_t)(slash - (colon + 1)) : strlen(colon + 1));
                 if (pl >= pcap) return -1; memcpy(port, colon + 1, pl); port[pl] = '\0'; }
    else       snprintf(port, pcap, "443");
    if(snprintf(path,pathcap,"%s",slash?slash:"/")>=(int)pathcap)return -1;
    return 0;
}

// Case-insensitive substring search over a bounded buffer.
static int mem_ci_has(const char *hay, int n, const char *needle)
{
    int nl = (int)strlen(needle);
    for (int i = 0; i + nl <= n; i++)
        if (strncasecmp(hay + i, needle, (size_t)nl) == 0) return 1;
    return 0;
}

// Dechunk a Transfer-Encoding: chunked body in place. Returns new length.
static int dechunk(unsigned char *body, int len)
{
    int in = 0, out = 0;
    while (in < len) {
        char *end; long sz = strtol((char *)body + in, &end, 16);
        if (end == (char *)body + in) break;
        while (in < len && body[in] != '\n') in++;
        in++;  // past the \n after the size line
        if (sz <= 0 || in + sz > len) break;
        memmove(body + out, body + in, (size_t)sz);
        out += (int)sz; in += (int)sz;
        if (in + 1 < len && body[in] == '\r') in += 2;  // trailing CRLF
    }
    return out;
}

// Bounded append: snprintf reports the length it would have written.
static int append_header(char *buf, size_t cap, int *len, const char *fmt, ...)
{
    if (*len < 0 || (size_t)*len >= cap) return -1;
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - (size_t)*len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - (size_t)*len) return -1;
    *len += n; return 0;
}

static int header_length(const unsigned char *buf, int n)
{
    for (int i = 0; i + 3 < n; i++)
        if (!memcmp(buf+i, "\r\n\r\n", 4)) return i+4;
    return 0;
}

static long content_length(const unsigned char *buf, int hdr)
{
    for (int i = 0; i + 17 < hdr; i++)
        if (buf[i] == '\n' && !strncasecmp((const char*)buf+i+1, "Content-Length:", 15)) {
            const char *s = (const char*)buf+i+16;
            while (*s == ' ' || *s == '\t') s++;
            if (*s < '0' || *s > '9') return -1;
            char *end; long v = strtol(s, &end, 10);
            return v >= 0 && end <= (const char*)buf+hdr ? v : -1;
        }
    return -1;
}

// Parse complete chunk framing without consuming it. 1 complete, 0 incomplete, -1 malformed.
static int chunks_complete(const unsigned char *b, int n)
{
    int i = 0;
    while (i < n) {
        unsigned long size = 0; int digits = 0;
        while (i < n) {
            unsigned c = b[i], v;
            if (c >= '0' && c <= '9') v = c-'0';
            else if (c >= 'a' && c <= 'f') v = c-'a'+10;
            else if (c >= 'A' && c <= 'F') v = c-'A'+10;
            else break;
            if (++digits > 8 || size > 0x0FFFFFFFul) return -1;
            size = size * 16 + v; i++;
        }
        if (i == n) return 0;
        if (!digits) return -1;
        if (b[i] != '\r' && b[i] != ';') return -1;
        while (i < n && b[i] != '\r') i++;
        if (i+1 >= n) return 0;
        if (b[i+1] != '\n') return -1;
        i += 2;
        if (!size) {
            if (i+1 < n && b[i]=='\r' && b[i+1]=='\n') return 1;
            return header_length(b+i, n-i) ? 1 : 0;
        }
        if (size > (unsigned long)(n-i)) return 0;
        i += (int)size;
        if (i+1 >= n) return 0;
        if (b[i]!='\r' || b[i+1]!='\n') return -1;
        i += 2;
    }
    return 0;
}

static unsigned long long deadline_ms(void) { return sceKernelGetProcessTimeWide()/1000ull; }

// Write the whole buffer; mbedtls_ssl_write may return partial. 0 on ok.
static int ssl_write_all(mbedtls_ssl_context *ssl, const unsigned char *buf, int len)
{
    int off = 0;
    unsigned long long end = deadline_ms() + 20000;
    while (off < len && deadline_ms() < end) {
        int r = mbedtls_ssl_write(ssl, buf + off, (size_t)(len - off));
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return -1;
        off += r;
    }
    return off == len ? 0 : -1;
}

// Append each Set-Cookie name=value pair from the header block to `jar`, a
// "; "-joined Cookie string. Bounded; silently stops when full.
static void collect_cookies(const char *hdr, int hdr_len, char *jar, size_t cap)
{
    if (!jar || cap == 0) return;
    for (int i = 0; i + 12 < hdr_len; i++) {
        if (hdr[i] != '\n') continue;
        if (strncasecmp(hdr + i + 1, "Set-Cookie:", 11) != 0) continue;
        int j = i + 12;
        while (j < hdr_len && hdr[j] == ' ') j++;
        // copy up to ';' or end of line
        char pair[256]; int k = 0;
        while (j < hdr_len && hdr[j] != ';' && hdr[j] != '\r' && hdr[j] != '\n'
               && k < (int)sizeof(pair) - 1)
            pair[k++] = hdr[j++];
        pair[k] = '\0';
        if (k == 0 || !strchr(pair, '=')) continue;
        size_t have = strlen(jar);
        size_t need = strlen(pair) + (have ? 2 : 0);
        if (have + need + 1 >= cap) continue;
        if (have) { strcat(jar, "; "); }
        strcat(jar, pair);
    }
}

// Core HTTPS request. `follow` chases 3xx as GET; `only_200` returns a body only on
// 200 (else any status with a body); `cookie_jar`, if set, collects Set-Cookie pairs.

/* Find an exact header field value. Return 0 absent, 1 found, -1 duplicate or oversized. */
static int file_header(const unsigned char *b,int n,const char *key,char *out,size_t cap){
    size_t k=strlen(key);int found=0;out[0]=0;
    for(int i=0;i+1<n;i++){
        if(b[i]!='\n')continue;
        int p=i+1;
        if(p+(int)k>=n||strncasecmp((const char*)b+p,key,k)||b[p+k]!=':')continue;
        if(found)return -1;
        p+=(int)k+1;while(p<n&&(b[p]==' '||b[p]=='\t'))p++;
        int e=p;while(e<n&&b[e]!='\r'&&b[e]!='\n')e++;
        while(e>p&&(b[e-1]==' '||b[e-1]=='\t'))e--;
        if((size_t)(e-p)>=cap)return -1;
        memcpy(out,b+p,e-p);out[e-p]=0;found=1;
    }
    return found;
}
typedef struct {
    mbedtls_ssl_context *ssl;unsigned char *buf;int pos,len;
    unsigned long long until;
} attachment_reader;
static int file_fill(attachment_reader *r){
    if(r->pos<r->len)return 1;
    r->pos=r->len=0;
    while(deadline_ms()<r->until){
        int n=mbedtls_ssl_read(r->ssl,r->buf,16384);
        if(n==MBEDTLS_ERR_SSL_WANT_READ||n==MBEDTLS_ERR_SSL_WANT_WRITE)continue;
        if(n==0||n==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)return 0;
        if(n<0)return -1;
        r->len=n;return 1;
    }
    return -1;
}
static int file_line(attachment_reader *r,char *line,int cap){
    int n=0;
    while(n+1<cap){
        if(file_fill(r)!=1)return -1;
        unsigned char c=r->buf[r->pos++];
        if(c=='\r'){
            if(file_fill(r)!=1||r->buf[r->pos++]!='\n')return -1;
            line[n]=0;return n;
        }
        if(c=='\n'||c==0)return -1;
        line[n++]=(char)c;
    }
    return -1;
}
static int file_bytes(attachment_reader *r,int count,int total,int *received,https_file_sink sink,https_file_progress progress,void *ctx){
    if(count<0||count>total-*received)return 0;
    while(count){
        if(!progress(ctx,*received,total)||file_fill(r)!=1)return 0;
        int n=r->len-r->pos;if(n>count)n=count;
        if(!sink(ctx,r->buf+r->pos,n))return 0;
        r->pos+=n;count-=n;*received+=n;
    }
    return 1;
}
static int file_chunks(attachment_reader *r,int total,int *received,https_file_sink sink,https_file_progress progress,void *ctx){
    char line[1024];
    for(;;){
        if(!progress(ctx,*received,total)||file_line(r,line,sizeof line)<0)return 0;
        unsigned long size=0;int digits=0;const char *p=line;
        for(;*p&&*p!=';';p++){
            unsigned d;if(*p>='0'&&*p<='9')d=*p-'0';
            else if(*p>='a'&&*p<='f')d=*p-'a'+10;
            else if(*p>='A'&&*p<='F')d=*p-'A'+10;else return 0;
            if(++digits>8||size>0x0ffffffful)return 0;
            size=size*16+d;
        }
        if(!digits||size>(unsigned)(total-*received))return 0;
        if(!size){
            /* Bound trailer size; require end of message and exact file size. */
            for(int i=0;i<64;i++){int n=file_line(r,line,sizeof line);if(n<0)return 0;if(!n)return *received==total;}
            return 0;
        }
        if(!file_bytes(r,(int)size,total,received,sink,progress,ctx))return 0;
        if(file_line(r,line,sizeof line)!=0)return 0;
    }
}

static int do_request(const char *method, const char *url, const char *cacert_path,
                      const char *const *headers, const unsigned char *body, int body_len,
                      unsigned char **out, int *out_len, long *http_code,
                      int max_bytes, int depth, int follow, int only_200,
                      char *cookie_jar, size_t cookie_cap,https_update_progress progress,
                      https_body_reader reader,https_body_progress sent_cb,void *reader_ctx,
                      https_file_sink sink,https_file_progress file_progress,void *file_ctx)
{
    if (depth > 5 || max_bytes < 0 || (!sink&&!max_bytes) || max_bytes > 0x3FFFFFFF) return -1;
    if(sink&&(!download_url_ok(url)||follow||headers||strcmp(method,"GET")||!file_progress||!file_progress(file_ctx,0,max_bytes)))return -1;
    if (!url || strpbrk(url, "\r\n\t ")) return -1;
    if(reader&&(follow||body||body_len<=0||strcmp(method,"POST")))return -1;
    if(progress&&!progress(0,0))return -1;

    // This client speaks TLS only: upgrade http:// to https://.
    char upgraded[4096];
    if (strncasecmp(url, "http://", 7) == 0) {
        if(progress || body || reader || cookie_jar) return -1;
        if (headers) for (int i = 0; headers[i]; ++i)
            if (!strncasecmp(headers[i], "Authorization:", 14) || !strncasecmp(headers[i], "Cookie:", 7)) return -1;
        snprintf(upgraded, sizeof(upgraded), "https://%s", url + 7);
        url = upgraded;
    }

    char host[128], port[8], path[4096];
    if (parse_url(url, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0)
        return -1;

    if (headers) for (int i = 0; headers[i]; ++i) {
        if (strpbrk(headers[i], "\r\n")) return -1;
        if (!strncasecmp(headers[i], "Authorization:", 14) ||
            !strncasecmp(headers[i], "Cookie:", 7)) {
            if (strcmp(port, "443") || strcasecmp(host, "discord.com")) return -1;
            if (follow) return -1; /* never follow a credential-bearing redirect */
        }
    }
    if(progress&&(strcmp(port,"443")|| (strcmp(host,"github.com")&&strcmp(host,"api.github.com")&&strcmp(host,"release-assets.githubusercontent.com")&&strcmp(host,"objects.githubusercontent.com")&&strcmp(host,"github-releases.githubusercontent.com"))))return -1;
    if (psa_crypto_init() != PSA_SUCCESS) return -1;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    console_dbgf("[https] resolving host");
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) { console_logf("[https] DNS failed"); return -1; }
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) { freeaddrinfo(res); return -1; }
    struct timeval tv = { 12, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, res->ai_addr, res->ai_addrlen) < 0) { console_logf("[https] connect failed"); close(fd); freeaddrinfo(res); return -1; }
    freeaddrinfo(res);

    mbedtls_ssl_context ssl;   mbedtls_ssl_config conf;
    mbedtls_entropy_context ent; mbedtls_ctr_drbg_context drbg;
    mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf);
    mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&drbg);

    int rc = -1, ret = -1;
    const char *pers = "cordless-https";
    if (mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent,
                              (const unsigned char *)pers, strlen(pers)) != 0) goto done;
    if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0) goto done;
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
    // Require valid server certificate and hostname for all connections.
    mbedtls_x509_crt *ca = ca_bundle_get();
    if (!ca) { console_logf("[tls] CA unavailable; refusing connection"); goto done; }
    mbedtls_ssl_conf_ca_chain(&conf, ca, NULL);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    if (mbedtls_ssl_setup(&ssl, &conf) != 0) goto done;
    if (mbedtls_ssl_set_hostname(&ssl, host) != 0) goto done;
    mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, NULL);
    unsigned long long handshake_end = deadline_ms() + 20000;
    do { rc = mbedtls_ssl_handshake(&ssl); }
    while ((rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) && deadline_ms() < handshake_end);
    if (rc != 0) { console_logf("[https] handshake rc=-0x%04x", -rc); goto done; }

    if (mbedtls_ssl_get_verify_result(&ssl) != 0) goto done;

    // Request line + headers.
    char req[8192];
    int rl = 0;
    if (append_header(req, sizeof req, &rl, "%s %s HTTP/1.1\r\nHost: %s\r\n", method, path, host)) goto done;
    int has_ua = 0, has_accept = 0;
    if (headers) for (int i = 0; headers[i]; i++) {
        if (strncasecmp(headers[i], "User-Agent:", 11) == 0) has_ua = 1;
        if (strncasecmp(headers[i], "Accept:", 7) == 0) has_accept = 1;
        if (append_header(req, sizeof req, &rl, "%s\r\n", headers[i])) goto done;
    }
    if (!has_ua && append_header(req, sizeof req, &rl, "User-Agent: ThePurpleChat\r\n")) goto done;
    if (!has_accept && append_header(req, sizeof req, &rl, "Accept: text/html,application/json,*/*\r\n")) goto done;
    if ((body||reader) && body_len > 0 && append_header(req, sizeof req, &rl, "Content-Length: %d\r\n", body_len)) goto done;
    if (append_header(req, sizeof req, &rl, "Accept-Encoding: identity\r\nConnection: close\r\n\r\n")) goto done;
    if (ssl_write_all(&ssl, (const unsigned char *)req, rl) != 0) goto done;
    if (body && body_len > 0 && ssl_write_all(&ssl, body, body_len) != 0) goto done;
    if(reader){
        unsigned char *chunk=malloc(16384);if(!chunk)goto done;
        int sent=0;unsigned long long upload_end=deadline_ms()+180000;
        while(sent<body_len&&deadline_ms()<upload_end){
            int want=body_len-sent;if(want>16384)want=16384;
            int got=reader(reader_ctx,chunk,want);
            if(got<=0||got>want||ssl_write_all(&ssl,chunk,got)!=0)break;
            sent+=got;if(sent_cb)sent_cb(reader_ctx,sent,body_len);
        }
        free(chunk);if(sent!=body_len)goto done;
    }

    /* Stream original bytes without allocating the attachment in RAM. Accept
     * exact Content-Length, bounded chunked framing, or a clean EOF with
     * exact size. Reject compressed/ambiguous responses and mismatched sizes. */
    if(sink){
        unsigned char *block=malloc(65537);if(!block)goto done;
        int used=0,hlen=0,received=0;long code=0;
        unsigned long long until=deadline_ms()+300000ULL;
        while(!hlen&&used<65536&&deadline_ms()<until&&file_progress(file_ctx,0,max_bytes)){
            int r=mbedtls_ssl_read(&ssl,block+used,65536-used);
            if(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE)continue;
            if(r<=0)break;
            used+=r;block[used]=0;hlen=header_length(block,used);
        }
        if(hlen&&sscanf((char*)block,"HTTP/%*d.%*d %ld",&code)==1){
            if(http_code)*http_code=code;
            char transfer[64],encoding[64],length[64];
            int te=file_header(block,hlen,"Transfer-Encoding",transfer,sizeof transfer);
            int ce=file_header(block,hlen,"Content-Encoding",encoding,sizeof encoding);
            int cl=file_header(block,hlen,"Content-Length",length,sizeof length);
            long expected=cl==1?content_length(block,hlen):-1;
            int chunked=te==1&&!strcasecmp(transfer,"chunked");
            console_logf("[download] response HTTP=%ld expected=%d length=%ld chunked=%d encoding_ok=%d",code,max_bytes,expected,chunked,ce==0||(ce==1&&!strcasecmp(encoding,"identity")));
            if(code==200&&te>=0&&ce>=0&&cl>=0&&(ce==0||!strcasecmp(encoding,"identity"))&&
                ((chunked&&cl==0)||(te==0&&(cl==0||expected==max_bytes)))){
                attachment_reader r={&ssl,block,hlen,used,until};
                int ok=0;
                if(chunked)ok=file_chunks(&r,max_bytes,&received,sink,file_progress,file_ctx);
                else if(cl==1){
                    ok=file_bytes(&r,max_bytes,max_bytes,&received,sink,file_progress,file_ctx)&&r.pos==r.len;
                }else{
                    ok=file_bytes(&r,max_bytes,max_bytes,&received,sink,file_progress,file_ctx)&&file_fill(&r)==0;
                }
                if(ok&&received==max_bytes&&file_progress(file_ctx,received,max_bytes))ret=0;
            }
        }
        console_logf("[download] transfer received=%d expected=%d rc=%d",received,max_bytes,ret);
        free(block);goto done;
    }
    // Stop at the HTTP message boundary rather than waiting for TCP EOF.
    int cap = 16384, n = 0, hdr_len = 0, chunked = 0, complete = 0;
    long expected = -1, code = 0;
    unsigned char *resp = malloc((size_t)cap + 1);
    if (!resp) goto done;
    unsigned long long read_end = deadline_ms() + (progress?120000:30000);
    while (deadline_ms() < read_end) {
        if(progress&&!progress(code==200&&hdr_len?n-hdr_len:0,code==200&&expected>0?(int)expected:0))break;
        if (n + 4096 > cap) {
            if (cap >= max_bytes + 65536) break;
            int next = cap * 2;
            if (next > max_bytes + 65536) next = max_bytes + 65536;
            unsigned char *q = realloc(resp, (size_t)next + 1);
            if (!q) break;
            resp = q; cap = next;
        }
        int r = mbedtls_ssl_read(&ssl, resp + n, cap - n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) {
            if (hdr_len && !chunked && expected < 0 && (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)) complete = 1;
            break;
        }
        n += r; resp[n] = 0;
        if (!hdr_len) {
            hdr_len = header_length(resp, n);
            if (!hdr_len) { if (n > 65536) break; continue; }
            if (sscanf((char*)resp, "HTTP/%*d.%*d %ld", &code) != 1) break;
            if (http_code) *http_code = code;
            expected = content_length(resp, hdr_len);
            chunked = mem_ci_has((char*)resp, hdr_len, "transfer-encoding: chunked") ||
                      mem_ci_has((char*)resp, hdr_len, "transfer-encoding:chunked");
            if (code == 204 || code == 304 || !strcmp(method, "HEAD")) { complete = 1; n = hdr_len; break; }
            if (!chunked && expected > max_bytes) break;
        }
        if (chunked) {
            int q = chunks_complete(resp + hdr_len, n - hdr_len);
            if (q < 0) break;
            if (q > 0) { complete = 1; break; }
        } else if (expected >= 0 && n-hdr_len >= expected) {
            n = hdr_len+(int)expected; complete = 1; break;
        }
    }
    if(code>=400||!complete)console_logf("[https] HTTP %ld bytes=%d complete=%d",code,n,complete);else console_dbgf("[https] HTTP %ld bytes=%d complete=%d",code,n,complete);
    if (!complete || !hdr_len) { free(resp); goto done; }
    unsigned char *hdr_end = resp + hdr_len;

    collect_cookies((char *)resp, hdr_len, cookie_jar, cookie_cap);

    // Redirect: follow Location as GET.
    if (follow && code >= 300 && code < 400) {
        char loc[4096] = "";
        for (int i = 0; i < hdr_len; i++)
            if (strncasecmp((char *)resp + i, "\nLocation:", 10) == 0 ||
                strncasecmp((char *)resp + i, "\nlocation:", 10) == 0) {
                int j = i + 10; while (j < hdr_len && (resp[j]==' ')) j++;
                int k = 0; while (j < hdr_len && resp[j] != '\r' && k < (int)sizeof loc-1) loc[k++] = resp[j++];
                loc[k] = '\0'; break;
            }
        free(resp);
        if (loc[0]) ret = do_request("GET", loc, cacert_path, headers, NULL, 0,
                                     out, out_len, http_code, max_bytes, depth+1, follow, only_200,
                                     cookie_jar, cookie_cap,progress,NULL,NULL,NULL,NULL,NULL,NULL);
        goto done;
    }

    int body_out = n - hdr_len;
    unsigned char *rbody = malloc(body_out > 0 ? body_out + 1 : 1);
    if (!rbody) { free(resp); goto done; }
    memcpy(rbody, hdr_end, (size_t)(body_out > 0 ? body_out : 0));
    free(resp);
    if (chunked) body_out = dechunk(rbody, body_out);
    if (body_out > max_bytes) { free(rbody); goto done; }
    if (body_out < 0) body_out = 0;
    rbody[body_out] = '\0';  // NUL-terminate for JSON callers

    if (only_200) {
        if (code == 200 && body_out > 0) { *out = rbody; *out_len = body_out; ret = 0; }
        else { free(rbody); ret = -1; }
    } else {
        *out = rbody; *out_len = body_out; ret = 0;  // any status: caller inspects code
    }

done:
    close(fd);
    mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg); mbedtls_entropy_free(&ent);
    return ret;
}

int https_get_mbedtls(const char *url, const char *cacert_path, unsigned char **out,
                      int *out_len, long *http_code, int max_bytes)
{
    *out = NULL; *out_len = 0;
    static const char *img_hdrs[] = { "User-Agent: Cordless", "Accept: image/*,*/*", NULL };
    return do_request("GET", url, cacert_path, img_hdrs, NULL, 0,
                      out, out_len, http_code, max_bytes, 0, 1 /*follow*/, 1 /*only_200*/,
                      NULL, 0,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
}
int https_get_update(const char *url,const char *ca,unsigned char **out,int *len,int max_bytes,https_update_progress progress){
    long code=0;*out=NULL;*len=0;
    static const char *hdr[]={"User-Agent: ThePurpleChat-Updater","Accept: application/json, application/octet-stream, */*",NULL};
    if(!progress)return -1;
    return do_request("GET",url,ca,hdr,NULL,0,out,len,&code,max_bytes,0,1,1,NULL,0,progress,NULL,NULL,NULL,NULL,NULL,NULL);
}

int https_request(const char *method, const char *url, const char *cacert_path,
                  const char *const *headers, const unsigned char *body, int body_len,
                  unsigned char **out, int *out_len, long *http_code, int max_bytes)
{
    return https_request_cookies(method, url, cacert_path, headers, body, body_len,
                                 out, out_len, http_code, max_bytes, NULL, 0);
}

int https_request_cookies(const char *method, const char *url, const char *cacert_path,
                          const char *const *headers, const unsigned char *body, int body_len,
                          unsigned char **out, int *out_len, long *http_code, int max_bytes,
                          char *cookie_jar, size_t cookie_cap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    unsigned char *o = NULL; int ol = 0;
    int r = do_request(method, url, cacert_path, headers, body, body_len,
                       &o, &ol, http_code, max_bytes, 0, 0 /*no follow*/, 0 /*any status*/,
                       cookie_jar, cookie_cap,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
    if (out) *out = o; else free(o);
    if (out_len) *out_len = ol;
    return r;
}

int https_request_stream(const char *method,const char *url,const char *ca,const char *const *headers,int body_len,https_body_reader reader,https_body_progress progress,void *ctx,long *http_code,int max_bytes){
    unsigned char *o=NULL;int n=0;if(http_code)*http_code=-1;
    if(!reader)return -1;
    int rc=do_request(method,url,ca,headers,NULL,body_len,&o,&n,http_code,max_bytes,0,0,0,NULL,0,NULL,reader,progress,ctx,NULL,NULL,NULL);
    free(o);return rc;
}

int https_get_attachment(const char *url,const char *ca,int expected,https_file_sink sink,https_file_progress progress,void *ctx,long *http_code){
    if(http_code)*http_code=-1;
    if(!sink||!progress||expected<0||expected>TPC_DOWNLOAD_LIMIT)return -1;
    return do_request("GET",url,ca,NULL,NULL,0,NULL,NULL,http_code,expected,0,0,1,NULL,0,NULL,NULL,NULL,NULL,sink,progress,ctx);
}
