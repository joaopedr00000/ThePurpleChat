# Privacidade / Privacy

## Português

O VitaDiscord é um cliente não oficial. A plataforma Discord recebe os dados necessários para autenticação, mensagens, mídias e chamadas; suas políticas e restrições continuam aplicáveis. O aplicativo não oferece anonimato nem garante proteção contra um console comprometido.

Nesta branch experimental, as credenciais novas só são persistidas após a configuração ou desbloqueio de um cofre local. Cancelar a solicitação inicia uma sessão temporária de credenciais, sem ler ou gravar o cofre. Isso não é ainda um modo privado completo: caches, notas, histórico e logs precisam de revisão adicional. A migração lê os formatos antigos apenas com autorização e tenta removê-los após verificar a cópia criptografada. A exclusão na memória flash não garante eliminação física.

O cofre usa AES-256-GCM e PBKDF2-HMAC-SHA256; a senha local é distinta da senha do Discord. As chamadas dependem do estado real do protocolo DAVE. Mensagens e anexos não devem ser anunciados como protegidos ponta a ponta pelo DAVE. Não envie arquivos de sessão ou logs com informações pessoais ao desenvolvedor.

## English

VitaDiscord is an unofficial client. Discord receives the data required for authentication, messages, media and calls; its policies and restrictions continue to apply. This client does not provide anonymity or protect against a compromised console.

In this experimental branch, new credentials are persisted only after configuring or unlocking a local vault. Canceling the prompt starts a temporary credential session without reading or writing the vault. This is not a complete private mode: caches, notes, history and logs still require review. Migration reads legacy formats only with authorization and attempts removal after authenticated readback. Flash deletion does not guarantee physical erasure.

The vault uses AES-256-GCM and PBKDF2-HMAC-SHA256; its local password is separate from the Discord password. Voice encryption depends on actual DAVE negotiation. Messages and attachments must not be represented as DAVE end-to-end encrypted. Do not send session files or logs containing personal information to the developer.
