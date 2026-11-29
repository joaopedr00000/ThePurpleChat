# Privacidade / Privacy

## Português

O ThePurpleChat é um cliente não oficial. A plataforma Discord recebe os dados necessários para autenticação, mensagens, mídias e chamadas; suas políticas e restrições continuam aplicáveis. O aplicativo não oferece anonimato nem garante proteção contra um console comprometido.

As credenciais são persistidas com criptografia AES-256-GCM por padrão, sem exigir senha pessoal. Em Configurações > Segurança e privacidade, a senha do cofre é opcional. No modo automático, uma chave aleatória de proteção fica em arquivo separado no armazenamento local; copiar todos os arquivos, inclusive essa chave, pode permitir acesso aos dados. No modo com senha, o mesmo segredo de armazenamento é protegido por uma chave derivada da senha. Ativar ou desativar a senha preserva as credenciais e chaves de notas/cache. Cancelar o desbloqueio de um cofre com senha inicia sessão temporária. A migração tenta remover os arquivos antigos após verificar a cópia criptografada. A exclusão na memória flash não garante eliminação física.

O cofre usa AES-256-GCM e PBKDF2-HMAC-SHA256; a senha local é distinta da senha do Discord. As chamadas dependem do estado real do protocolo DAVE. Mensagens e anexos não devem ser anunciados como protegidos ponta a ponta pelo DAVE. Não envie arquivos de sessão ou logs com informações pessoais ao desenvolvedor.

Os registros de diagnóstico ficam somente no armazenamento local. O modo avançado e a coleta de desempenho são opcionais e desligam ao reiniciar. Argumentos textuais e formatos dinâmicos são omitidos para reduzir o risco de exposição; isso não é garantia de anonimização completa. A exportação é local e não inclui logs de formato antigo. Revise o arquivo antes de compartilhar. Veja [Diagnóstico](docs/DIAGNOSTICS.md).

## English

ThePurpleChat is an unofficial client. Discord receives the data required for authentication, messages, media and calls; its policies and restrictions continue to apply. This client does not provide anonymity or protect against a compromised console.

Credentials are persisted using AES-256-GCM by default, without a personal password. Settings > Security & privacy allows optional password protection. Automatic mode stores a randomly generated wrapping key in a separate local storage file; copying all files including that key may expose data. Password mode protects the same storage root using a password-derived key. Switching modes preserves credentials and note/cache keys. Canceling a password-protected vault unlock starts a temporary session. Migration attempts removal of old files after authenticated readback. Flash deletion does not guarantee physical erasure.

The vault uses AES-256-GCM and PBKDF2-HMAC-SHA256; its local password is separate from the Discord password. Voice encryption depends on actual DAVE negotiation. Messages and attachments must not be represented as DAVE end-to-end encrypted. Do not send session files or logs containing personal information to the developer.

Diagnostic logs are stored locally. Advanced and performance logging are opt-in for the current session. Textual arguments and dynamic formats are omitted to reduce exposure; this is not a guarantee of complete anonymization. Exports are local and exclude older-format logs. Review the report before sharing. See [Diagnostics](docs/DIAGNOSTICS.md).
