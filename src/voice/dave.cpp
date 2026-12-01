// C++ bridge to the mlspp MLS engine + the mbedTLS HPKE shim, exposed to the
// plain-C voice gateway through the extern "C" surface in dave.h.

#include "voice/dave.h"
#include "voice/dave_frame.h"

#include <mls/crypto.h>
#include <mls/core_types.h>
#include <mls/credential.h>
#include <mls/messages.h>
#include <mls/key_schedule.h>
#include <mls/state.h>
#include <tls/tls_syntax.h>

#include <hpke/hpke.h>
#include <hpke/random.h>
#include <hpke/signature.h>

#include <bytes/bytes.h>

#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <optional>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <utility>

#include "console.h"

namespace h = mlspp::hpke;
using mlspp::bytes_ns::bytes;
using mlspp::bytes_ns::from_ascii;


static int
selftest_hpke()
{
  int fails = 0;

  // 1. ECDSA-P256 sign / verify, including tamper rejection.
  const auto& sig = h::Signature::get<h::Signature::ID::P256_SHA256>();
  auto sk = sig.generate_key_pair();
  auto pk = sk->public_key();
  auto msg = from_ascii("cordless dave selftest message");
  auto signature = sig.sign(msg, *sk);
  if (!sig.verify(msg, signature, *pk)) {
    fails |= 1;
  }
  auto tampered = msg;
  tampered.at(0) ^= 0xFF;
  if (sig.verify(tampered, signature, *pk)) {
    fails |= 2;  // a modified message must not verify
  }

  // 2. DHKEM-P256 encap / decap must agree on the shared secret.
  const auto& kem = h::KEM::get<h::KEM::ID::DHKEM_P256_SHA256>();
  auto skR = kem.derive_key_pair(h::random_bytes(32));
  auto pkR = skR->public_key();
  auto [ss_s, enc] = kem.encap(*pkR);
  auto ss_r = kem.decap(enc, *skR);
  if (ss_s != ss_r) {
    fails |= 4;
  }

  // 3. Full HPKE base-mode seal/open.
  auto hpke =
    h::HPKE(h::KEM::ID::DHKEM_P256_SHA256, h::KDF::ID::HKDF_SHA256,
            h::AEAD::ID::AES_128_GCM);
  auto info = from_ascii("cordless-dave");
  auto sender = hpke.setup_base_s(*pkR, info);
  auto receiver = hpke.setup_base_r(sender.first, *skR, info);
  auto aad = from_ascii("frame-aad");
  auto pt = from_ascii("end-to-end encrypted voice");
  auto ct = sender.second.seal(aad, pt);
  auto opened = receiver.open(aad, ct);
  if (!opened.has_value() || opened.value() != pt) {
    fails |= 8;
  }

  return fails;
}

static int
selftest_frame()
{
  // DAVE frame codec round-trip.
  uint8_t key[16];
  for (int i = 0; i < 16; i++) {
    key[i] = (uint8_t)(0x30 + i);
  }
  const char *plain = "opus-frame-payload-0123456789abcdef";
  size_t plen = std::strlen(plain);

  uint8_t wrapped[128];
  int wlen = dave_frame_encrypt(
    key, 0x11223344u, (const uint8_t *)plain, plen, wrapped, sizeof(wrapped));
  if (wlen < 0) {
    return 1;
  }

  // Independent AES-GCM known-answer vector, little-endian wire nonce.
  static const uint8_t expected[]={0x1c,0xce,0x4c,0xc1,0x6c,0x32,0x38,0x94,0x38,0x99,0x12,0xef,0x49,0x3f,0xf1,0x37,0x8f,0x5e,0x74,0xe9,0xe0,0x7e,0xaf,0x1e,0xea,0xe5,0xcf,0x39,0xdf,0x46,0x0f,0x09,0x5f,0xd6,0x67,0x30,0xd9,0x7b,0x08,0xdf,0x30,0x17,0x3e};
  if((size_t)wlen<sizeof expected||std::memcmp(wrapped,expected,sizeof expected)!=0)return 16;
  uint32_t nonce = 0;
  if (dave_frame_peek_nonce(wrapped, (size_t)wlen, &nonce) != 0 ||
      nonce != 0x11223344u) {
    return 2;
  }

  uint8_t out[128];
  int olen =
    dave_frame_decrypt(key, wrapped, (size_t)wlen, out, sizeof(out), nullptr);
  if (olen != (int)plen || std::memcmp(out, plain, plen) != 0) {
    return 4;
  }

  // A corrupted tag must fail authentication.
  wrapped[plen] ^= 0xFF;
  if (dave_frame_decrypt(key, wrapped, (size_t)wlen, out, sizeof(out),
                         nullptr) >= 0) {
    return 8;
  }

  return 0;
}

static int selftest_mls_protocol();

extern "C" int
dave_selftest(void)
{
  int fails = 0;
  try {
    fails |= selftest_hpke();
    int mls=selftest_mls_protocol();
    console_logf("[dave] two-peer MLS selftest result=%d",mls);
    if(mls)fails|=64;
    int frame = selftest_frame();
    if (frame != 0) {
      console_logf("[dave] selftest frame codec failed (0x%x)", frame);
      fails |= 32;
    }
  } catch (const std::exception& e) {
    console_logf("[dave] selftest threw: %s", e.what());
    fails |= 16;
  } catch (...) {
    fails |= 16;
  }

  if (fails == 0) {
    console_logf("[dave] crypto selftest PASS (ECDSA-P256, DHKEM-P256, HPKE, "
                 "frame codec)");
  } else {
    console_logf("[dave] crypto selftest FAIL mask=0x%x", fails);
  }
  return fails;
}


namespace {

// MLS credential identity = big-endian u64 user id.
bytes
be64(uint64_t v)
{
  std::vector<uint8_t> b(8);
  for (int i = 0; i < 8; i++) {
    b[7 - i] = (uint8_t)(v >> (8 * i));
  }
  return b;
}

// Secure Frames exporter context = little-endian u64 user id.
bytes
le64(uint64_t v)
{
  std::vector<uint8_t> b(8);
  for (int i = 0; i < 8; i++) {
    b[i] = (uint8_t)(v >> (8 * i));
  }
  return b;
}

bytes
to_bytes(const uint8_t* p, size_t n)
{
  return std::vector<uint8_t>(p, p + n);
}

uint64_t
parse_uid(const char* s)
{
  return s ? (uint64_t)std::strtoull(s, nullptr, 10) : 0;
}

}  // namespace

struct dave_session
{
  std::string user_id;
  uint64_t user_id_u64;
  uint64_t group_id;
  mlspp::CipherSuite suite;
  mlspp::SignaturePrivateKey sig_priv;
  mlspp::HPKEPrivateKey init_priv;  // KeyPackage.init_key
  mlspp::HPKEPrivateKey leaf_priv;  // LeafNode.encryption_key
  std::optional<mlspp::ExternalSender> ext_sender;
  std::optional<mlspp::LeafNode> self_leaf;
  std::set<uint64_t> recognized_users;
  std::optional<mlspp::KeyPackage> my_kp;
  std::optional<mlspp::State> state;
  bool established=false;
  std::optional<mlspp::State> pending_state;
  std::vector<std::pair<bytes,mlspp::State>> outbound;
  std::vector<std::pair<bytes,mlspp::MLSMessage>> proposals;

  dave_session(const std::string& uid, uint64_t gid)
    : user_id(uid)
    , user_id_u64(parse_uid(uid.c_str()))
    , group_id(gid)
    , suite(mlspp::CipherSuite::ID::P256_AES128GCM_SHA256_P256)
    , sig_priv(mlspp::SignaturePrivateKey::generate(suite))
    , init_priv(mlspp::HPKEPrivateKey::generate(suite))
    , leaf_priv(mlspp::HPKEPrivateKey::generate(suite))
  {
  }

  mlspp::LeafNode build_leaf() const
  {
    auto caps = mlspp::Capabilities::create_default();
    caps.cipher_suites = { mlspp::CipherSuite::ID::P256_AES128GCM_SHA256_P256 };
    caps.credentials = { mlspp::CredentialType::basic };
    auto cred = mlspp::Credential::basic(be64(user_id_u64));
    return mlspp::LeafNode(suite,
                           leaf_priv.public_key,
                           sig_priv.public_key,
                           cred,
                           caps,
                           mlspp::Lifetime::create_default(),
                           mlspp::ExtensionList{},
                           sig_priv);
  }

  const mlspp::LeafNode& leaf(){if(!self_leaf)self_leaf=build_leaf();return *self_leaf;}
  bool recognized(const mlspp::Credential& c) const {
    if(c.type()!=mlspp::CredentialType::basic)return false;
    const auto& b=c.get<mlspp::BasicCredential>().identity;
    if(b.size()!=8)return false;
    uint64_t id=0;for(auto x:b)id=(id<<8)|x;
    return id==user_id_u64||recognized_users.count(id)!=0;
  }
  bool valid_welcome(const mlspp::State& st) const {
    if(!ext_sender||st.group_id()!=be64(group_id))return false;
    auto ext=st.extensions().find<mlspp::ExternalSendersExtension>();
    if(!ext||ext->senders.size()!=1||mlspp::tls::marshal(ext->senders.front())!=mlspp::tls::marshal(*ext_sender))return false;
    for(const auto& node:st.roster())if(!recognized(node.credential))return false;
    return true;
  }
  mlspp::ExtensionList group_extensions() const
  {
    mlspp::ExtensionList exts;
    if (ext_sender) {
      exts.add(mlspp::ExternalSendersExtension{
        { { ext_sender->signature_key, ext_sender->credential } } });
    }
    return exts;
  }
};

extern "C" dave_session*
dave_session_create(const char* self_user_id, uint64_t group_id)
{
  try {
    auto* s = new dave_session(self_user_id ? self_user_id : "", group_id);
    console_dbgf("[dave] session created (cs2 P256, user=%s)", s->user_id.c_str());
    return s;
  } catch (const std::exception& e) {
    console_logf("[dave] session create failed: %s", e.what());
    return nullptr;
  } catch (...) {
    return nullptr;
  }
}

extern "C" void
dave_session_free(dave_session* s)
{
  delete s;
}

extern "C" int
dave_established(dave_session* s)
{
  return (s && s->state && s->established) ? 1 : 0;
}

extern "C" void
dave_recognize_user(dave_session* s,const char* uid,int present){
  if(!s||!uid)return;
  uint64_t id=parse_uid(uid);if(!id||id==s->user_id_u64)return;
  try {if(present)s->recognized_users.insert(id);else s->recognized_users.erase(id);}catch(...){console_logf("[dave] roster allocation failed");}
}
extern "C" void
dave_reset(dave_session* s)
{
  if (s) {
    s->state.reset();s->pending_state.reset();s->outbound.clear();s->proposals.clear();s->established=false;
    s->my_kp.reset();
  }
}

extern "C" int
dave_on_external_sender(dave_session* s, const uint8_t* pkg, size_t len)
{
  if (!s || !pkg) {
    return -1;
  }
  try {
    s->ext_sender = mlspp::tls::get<mlspp::ExternalSender>(to_bytes(pkg, len));
    if(!s->established&&!s->state)return dave_prepare_epoch(s,1);
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] external_sender parse: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_make_key_package(dave_session* s, uint8_t* out, size_t* len, size_t cap)
{
  if (!s || !out || !len) {
    return -1;
  }
  try {
    const auto& leaf = s->leaf();
    s->init_priv=mlspp::HPKEPrivateKey::generate(s->suite);
    mlspp::KeyPackage kp(
      s->suite, s->init_priv.public_key, leaf, mlspp::ExtensionList{}, s->sig_priv);
    s->my_kp = kp;
    auto m = mlspp::tls::marshal(kp);
    if (m.size() > cap) {
      return -1;
    }
    std::memcpy(out, m.data(), m.size());
    *len = m.size();
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] key_package: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_prepare_epoch(dave_session* s, uint64_t epoch)
{
  if (!s) {
    return -1;
  }
  if (epoch != 1) {
    return 0;  // nothing to build for epochs after 1
  }
  if (!s->ext_sender) {
    return -1;
  }
  try {
    const auto& leaf = s->leaf();
    mlspp::State st(be64(s->group_id),
                    s->suite,
                    s->leaf_priv,
                    s->sig_priv,
                    leaf,
                    s->group_extensions());
    s->state = std::move(st);s->established=false;s->pending_state.reset();s->outbound.clear();s->proposals.clear();
    console_logf("[dave] pending MLS group created");
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] create group: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_on_welcome(dave_session* s, const uint8_t* data, size_t len,
                const char* const* recognized, int nrecognized)
{
  if (!s || !data || !s->my_kp) {
    return -1;
  }
  (void)recognized;
  (void)nrecognized;  // recognition maintained from voice gateway op11/13
  try {
    auto welcome = mlspp::tls::get<mlspp::Welcome>(to_bytes(data, len));
    mlspp::State st(s->init_priv,
                    s->leaf_priv,
                    s->sig_priv,
                    *s->my_kp,
                    welcome,
                    std::nullopt,  // ratchet tree is inline in the Welcome
                    {});  // no PSKs
    if(!s->valid_welcome(st)){console_logf("[dave] welcome validation failed");return -1;}
    s->state = std::move(st);s->established=true;s->pending_state.reset();s->outbound.clear();s->proposals.clear();s->my_kp.reset();
    console_logf("[dave] welcome members=%u",(unsigned)s->state->roster().size());
    console_logf("[dave] joined MLS group via welcome, epoch=%llu",
                 (unsigned long long)s->state->epoch());
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] welcome: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_on_commit(dave_session* s, const uint8_t* data, size_t len)
{
  if (!s || !s->state || !data) {
    return -1;
  }
  try {
    auto msg = mlspp::tls::get<mlspp::MLSMessage>(to_bytes(data, len));
    auto raw=to_bytes(data,len);
    std::optional<mlspp::State> cached;
    for(auto &candidate:s->outbound)if(candidate.first==raw){cached=candidate.second;break;}
    if(!s->established&&!cached)return -1;
    auto next = (s->pending_state?*s->pending_state:*s->state).handle(msg,std::move(cached));
    if (!next) return -1;
    s->state = std::move(*next);s->established=true;s->pending_state.reset();s->outbound.clear();s->proposals.clear();
    console_dbgf("[dave] processed commit, epoch=%llu",
                 (unsigned long long)s->state->epoch());
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] commit: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_on_proposals(dave_session* s, const uint8_t* data, size_t len,
                  const char* const* recognized, int nrecognized, uint8_t* out,
                  size_t* out_len, size_t cap, uint8_t* wout, size_t* wout_len,
                  size_t wcap)
{
  if(out_len)*out_len=0;
  if(wout_len)*wout_len=0;
  if (!s || !s->state || !data || !out || !out_len || !wout || !wout_len) {
    return -1;
  }
  (void)recognized;
  (void)nrecognized;  // recognition maintained from voice gateway op11/13
  try {
    // Proposals from the external sender: a TLS list of MLSMessage. Cache each
    // via handle(), then produce a Commit (all v1.0 members are committers).
    if(len<2||data[0]>1)return -1;
    mlspp::tls::istream stream(to_bytes(data,len));bool revoke=false;stream>>revoke;
    auto queued=s->proposals;
    auto next_state=*s->state;
    if(revoke){std::vector<bytes> refs;stream>>refs;for(const auto& ref:refs){bool found=false;for(auto it=queued.begin();it!=queued.end();++it)if(it->first==ref){queued.erase(it);found=true;break;}if(!found)return -1;}}
    else {
      std::vector<mlspp::MLSMessage> msgs;stream>>msgs;unsigned adds=0,removes=0;
      for(auto& m:msgs){
        auto validated=next_state.unwrap(m);
        const auto& ac=validated.authenticated_content();
        if(ac.wire_format!=mlspp::WireFormat::mls_public_message||ac.content.epoch!=next_state.epoch()||
           ac.content.sender.sender_type()!=mlspp::SenderType::external||ac.content.content_type()!=mlspp::ContentType::proposal){
          console_logf("[dave] rejected proposal envelope");return -1;
        }
        const auto& proposal=mlspp::tls::var::get<mlspp::Proposal>(ac.content.content);
        if(proposal.proposal_type()==mlspp::ProposalType::add){
          adds++;
          const auto& leaf=mlspp::tls::var::get<mlspp::Add>(proposal.content).key_package.leaf_node;
          if(!s->recognized(leaf.credential)){console_logf("[dave] rejected unrecognized add");return -1;}
        }else if(proposal.proposal_type()==mlspp::ProposalType::remove){removes++;}
        else{console_logf("[dave] rejected proposal type=%u",(unsigned)proposal.proposal_type());return -1;}
        auto ref=s->suite.ref(ac);bool found=false;
        for(const auto& q:queued)if(q.first==ref)found=true;
        if(!found)queued.emplace_back(ref,m);
      }
      console_logf("[dave] proposals add=%u remove=%u recognized=%u",adds,removes,(unsigned)s->recognized_users.size());
    }
    console_logf("[dave] proposals revoke=%d queued=%u epoch=%llu established=%d",(int)revoke,(unsigned)queued.size(),(unsigned long long)s->state->epoch(),(int)s->established);
    for(auto& q:queued)next_state.handle(q.second);
    if(queued.empty()){s->proposals.clear();s->pending_state.reset();return 0;}
    // inline_tree=true so the emitted Welcome carries the ratchet tree; the join
    // path (dave_on_welcome) reads it with tree=nullopt, so both must agree.
    mlspp::CommitOpts opts{};
    opts.inline_tree = true;
    opts.force_path = false;
    auto [commit, welcome, next] =
      next_state.commit(mlspp::hpke::random_bytes(32), opts, {});
    // Marshal and bounds-check both Commit and Welcome before advancing the epoch,
    // so a too-small buffer leaves MLS state untouched.
    auto mc = mlspp::tls::marshal(commit);
    auto mw = welcome.secrets.empty()?std::vector<uint8_t>{}:mlspp::tls::marshal(welcome);
    if (mc.size() > cap || mw.size() > wcap) {
      return -1;
    }
    s->pending_state=std::move(next_state);s->proposals=std::move(queued);
    if(s->outbound.size()>=8)s->outbound.erase(s->outbound.begin());
    s->outbound.emplace_back(mc,std::move(next));
    std::memcpy(out, mc.data(), mc.size());
    *out_len = mc.size();
    if(mw.size())std::memcpy(wout, mw.data(), mw.size());
    *wout_len = mw.size();
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] proposals: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

extern "C" int
dave_sender_key(dave_session* s, const char* sender_user_id, uint8_t generation,
                uint8_t out_key[16])
{
  if (!s || !s->state || !s->established || !sender_user_id) {
    return -1;
  }
  try {
    uint64_t uid = parse_uid(sender_user_id);
    // base = MLS-Exporter("Discord Secure Frames v0", LE64(user_id), 16); the
    // exporter hashes the context internally, so pass the raw 8 bytes.
    bool member=false;for(const auto& node:s->state->roster()){
      if(node.credential.type()==mlspp::CredentialType::basic&&node.credential.get<mlspp::BasicCredential>().identity==be64(uid)){member=true;break;}
    }
    if(!member)return -1;
    auto base = s->state->do_export("Discord Secure Frames v0", le64(uid), 16);
    mlspp::HashRatchet ratchet(s->suite, base);
    auto kn = ratchet.get(generation);
    if (kn.key.size() < 16) {
      return -1;
    }
    std::memcpy(out_key, kn.key.data(), 16);
    return 0;
  } catch (const std::exception& e) {
    console_logf("[dave] sender_key: %s", e.what());
    return -1;
  } catch (...) {
    return -1;
  }
}

/* Two independent session objects, real signed external proposal and wire
 * Welcome; exercise the path that the primitive-only selftest never covered.
 * No account credentials, network, or real participant identifiers. */
static int selftest_mls_protocol(){
  const uint64_t gid=99887766554433ULL;
  const char* ua="11111111111111111";
  const char* ub="22222222222222222";
  auto suite=mlspp::CipherSuite(mlspp::CipherSuite::ID::P256_AES128GCM_SHA256_P256);
  auto extpriv=mlspp::SignaturePrivateKey::generate(suite);
  mlspp::ExternalSender ext{extpriv.public_key,mlspp::Credential::basic({0,1,1,0})};
  auto wire=mlspp::tls::marshal(ext);
  std::unique_ptr<dave_session,decltype(&dave_session_free)> a(dave_session_create(ua,gid),dave_session_free),b(dave_session_create(ub,gid),dave_session_free);
  if(!a||!b)return 1;
  dave_recognize_user(a.get(),ub,1);dave_recognize_user(b.get(),ua,1);
  if(dave_on_external_sender(a.get(),wire.data(),wire.size())||dave_on_external_sender(b.get(),wire.data(),wire.size()))return 2;
  std::vector<uint8_t> kp(8192),cb(32768),wb(32768);size_t kl=0,cl=0,wl=0;
  if(dave_make_key_package(b.get(),kp.data(),&kl,kp.size()))return 3;
  auto obj=mlspp::tls::get<mlspp::KeyPackage>(to_bytes(kp.data(),kl));
  auto add=mlspp::external_proposal(suite,be64(gid),0,mlspp::Proposal{mlspp::Add{obj}},0,extpriv);
  mlspp::tls::ostream os;os<<uint8_t(0)<<std::vector<mlspp::MLSMessage>{add};
  auto proposal=os.bytes();
  if(dave_on_proposals(a.get(),proposal.data(),proposal.size(),nullptr,0,cb.data(),&cl,cb.size(),wb.data(),&wl,wb.size())||!cl||!wl)return 4;
  if(dave_on_commit(a.get(),cb.data(),cl))return 5;
  if(dave_on_welcome(b.get(),wb.data(),wl,nullptr,0))return 6;
  for(auto uid:{ua,ub}){
    uint8_t k1[16],k2[16];
    for(uint8_t gen:{uint8_t(0),uint8_t(1)}){
      if(dave_sender_key(a.get(),uid,gen,k1)||dave_sender_key(b.get(),uid,gen,k2)||std::memcmp(k1,k2,16))return 7;
    }
  }
  return 0;
}
