# VitaDiscord 1.02 beta — teste físico

Use uma conta secundária. Faça backup de ux0:data/cordless. O título ainda é CRDL00001 (substitui Cordless). Não envie token, QR de login, credenciais ou conversas privadas nos logs.

## Instalação e UI
- [ ] Instalar VPK e abrir LiveArea; anotar versão.
- [ ] Login QR; sair, reiniciar, testar conta salva.
- [ ] Navegar servidores, canais, categorias, DMs e grupos pelo toque.
- [ ] L/R recolhem/abrem painéis; setas do cabeçalho funcionam.
- [ ] Barra Messages / Friends / You; perfil e configurações.
- [ ] Tema claro/escuro, tamanho de fonte, densidade, sem cortes.
- [ ] Deslizar listas, carregar mensagens antigas e voltar ao fim.
- [ ] Notificações visuais, menções, presença e digitação.

## Teclado e mensagens
- [ ] Triângulo e toque no campo de composição abrem teclado.
- [ ] Digitar português: ação, coração, São Paulo, ç, á, ê, ã.
- [ ] Digitar emoji 😀 e editar/cancelar; testar texto longo.
- [ ] Repetir abrir/fechar 10 vezes, alternar canal, testar após suspender.
- [ ] Enviar, responder, editar, apagar, reagir, encaminhar, mencionar.
- [ ] Testar pesquisa, convite e outros campos que usam IME.
- [ ] Cancelar com START; não deve enviar nem travar.
- [ ] Desconectar Wi-Fi durante envio; observar erro e recuperar conexão.
- [ ] Se inline falhar, observar fallback de teclado do sistema e log [ime].

## Mídia e funções herdadas (não validadas no hardware neste fork)
- [ ] Fotos, GIFs, WebP, emojis, anexos, vídeos e mensagens de voz gravadas.
- [ ] Enviar foto da galeria; câmera para anexar foto (não videochamada).
- [ ] Perfil, amigos, bloqueio, múltiplas contas, threads, fóruns, pins, polls e permissões.

## Voz (somente voice-experimental; não validado)
- [ ] Entrar deliberadamente em canal de voz; status de conexão.
- [ ] Ouvir outro participante; confirmar que o microfone começa mudo.
- [ ] Desmutar, conversar, mutar, confirmar ausência de voz enviada.
- [ ] Sair da chamada, entrar novamente, mudar canal e sair da conta.
- [ ] Verificar áudio por 5 minutos, distorção, cortes, atraso e travamentos.
- [ ] Perder Wi-Fi durante chamada e recuperar.
- [ ] Logs de [voice] e [dave]; não compartilhar dados privados.

## Não implementado — não testar como funcional
- Recepção de vídeo de videochamadas e Go Live; negociação de mídia, DAVE de vídeo, jitter buffer e integração do decoder H.264.
- Chamadas privadas, tela compartilhada e chamadas em segundo plano durante jogos.
- Tradução PT-BR completa e equivalência visual integral ao Fluxer.

Relato: versão, modelo Vita, firmware, teste, resultado (OK/FALHOU/NÃO TESTADO), passos de reprodução, captura de tela e log sanitizado em ux0:data/cordless/log.txt.
