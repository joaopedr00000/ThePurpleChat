# Checklist de homologação — O Chat Roxo (ThePurpleChat)

**Objetivo:** decidir se a compilação Voice Experimental pode ser distribuída publicamente como beta. Não é certificação de segurança nem autorização do serviço. Registre versão, SHA do commit, modelo do Vita (1000/2000 ou PS TV), firmware, Wi-Fi, duração e resultado de cada item: OK / FALHOU / NÃO TESTADO / N/A. Use somente onde permitido, sem conta importante e sem compartilhar credenciais. Não tente contornar restrições regionais.

## 1. Instalação e novo armazenamento (bloqueador)
- [ ] Fazer backup privado da pasta antiga, se precisar preservar dados; instalar o VPK correto sem desinstalar desnecessariamente.
- [ ] Abrir com a pasta antiga presente: confirmar que ux0:data/cordless permanece intacta (o teste anterior de exclusão não se aplica à distribuição).
- [ ] Conferir no VitaShell ux0:data/discord e subpastas account, logs, cache/images, media/sounds, settings e updates.
- [ ] Confirmar que a galeria e arquivos de outros aplicativos continuam intactos.
- [ ] Em instalação sem dados novos, confirmar login inicial sem importar contas ou preferências legadas.
- [ ] Fechar e abrir novamente; confirmar que os dados novos e antigos permanecem.
- [ ] Em aparelho de teste, verificar primeiro boot sem pasta antiga e falha de armazenamento sem iniciar login. Não provocar corrupção real do cartão.
- [ ] Confirmar logs em ux0:data/discord/logs/log.txt e log.prev.txt após novo boot.

## 2. Autenticação e contas (bloqueador)
- [ ] Login QR, aprovação no celular, QR expirado, cancelamento, nova tentativa.
- [ ] Login nativo experimental com e-mail/senha; verificar 2FA TOTP e, quando disponível, SMS/código de recuperação; CAPTCHA deve falhar de forma compreensível, sem bypass.
- [ ] Fechar/reabrir três vezes: conta persiste sem exigir senha do cofre.
- [ ] Adicionar segunda conta, alternar A/B, retornar A, sair de uma conta sem apagar a outra.
- [ ] Cancelar autenticação, desligar Wi-Fi durante validação e reconectar.
- [ ] Sessão revogada/expirada: erro claro, sem loop de login nem tentativas repetidas indevidas.
- [ ] Confirmar que o teclado de senha oculta texto e não exibe conteúdo residual.
- [ ] Se testar importação explícita de sessão, remover arquivos sensíveis em texto aberto após persistência; não os compartilhar.

## 3. Segurança e privacidade (bloqueador)
- [ ] Verificar que cofre automático salva credenciais criptografadas na pasta account; não abrir/exibir tokens reais em capturas ou logs.
- [ ] Habilitar senha opcional do cofre, reiniciar, testar senha correta, incorreta e cancelamento para sessão temporária.
- [ ] Desabilitar senha do cofre com a senha atual; confirmar persistência automática e preservação de dados novos.
- [ ] Testar senha local de desbloqueio (Unlock Password), separada da senha da conta/cofre.
- [ ] Criar notas diferentes em A/B, alternar e reiniciar; confirmar que cada conta vê somente suas notas.
- [ ] Verificar cache criptografado por conta, troca de perfil sem vazamento de imagens e funcionamento em sessão temporária.
- [ ] Confirmar que os logs enviados para suporte são sanitizados; nunca anexar tokens, QR, chaves, senhas ou conversas privadas.
- [ ] Revisar permissões UNSAFE, limitações do armazenamento automático e avisos de dependências antes da publicação.
- [ ] Confirmar CI de cofre, storage, idiomas, aviso, SBOM e CodeQL/fuzzing quando disponíveis; revisar resultados, não apenas conclusão verde.

## 4. Mensagens e comunidades
- [ ] Enviar/receber DM e mensagens de canal; testar histórico antigo, rolagem, edição, resposta, exclusão, reações, menções, encaminhamento.
- [ ] Testar grupo privado, criação de grupo, enquetes, threads, fóruns, fixadas, categorias, pastas, convites e permissões nos locais que permitem.
- [ ] Pesquisa de amigos, perfil expandido, presença, bloqueio, favoritos e notas; verificar persistência após reinício.
- [ ] Receber mensagens de duas pessoas: contador sobre avatar, atualização, limpeza ao abrir conversa, exclusão das próprias mensagens da contagem.
- [ ] Notificações visuais, prévia, botão R, sons de mensagem e opção de silenciar.
- [ ] Testar perda de conexão durante envio; confirmar erro/recuperação sem duplicatas.

## 5. Teclado, controles e interface
- [ ] Abrir/fechar teclado 20 vezes, enviar/cancelar, trocar de canal, tocar fora e suspender/retomar.
- [ ] Digitar acentos (ação, coração, São Paulo), emoji, texto longo, quebras de linha e formatação; conferir final do texto e nenhum envio indevido.
- [ ] Testar toque, direcional, analógico, X, círculo, quadrado, triângulo, L/R, START e SELECT em cada contexto; nenhum botão deve disparar duas ações inesperadas.
- [ ] Menus de opções, amigos, notificações, painéis e configurações; alternar tema, fonte, densidade e relógio.
- [ ] Verificar LiveArea, logo giratório, textos cortados, caracteres inválidos e pequenos glitches gráficos.
- [ ] Conferir 19 idiomas disponíveis; validar pelo menos PT-BR, inglês, espanhol, francês, alemão e idiomas com alfabetos diferentes; registrar falhas de tradução/glyphs.

## 6. Voz experimental (bloqueador para distribuir a edição de voz)
- [ ] Fazer e receber chamadas privadas, grupo e canal de voz onde permitido.
- [ ] Aceitar, recusar, cancelar antes de atender, encerrar; conferir animação de chamada e sons.
- [ ] Alternar compacto/expandido sem interromper voz; verificar avatares, nomes e indicador de fala.
- [ ] Confirmar microfone inicialmente mudo; testar áudio nos dois sentidos, mute/deafen, PTT, volume individual, ganho global e sensibilidade.
- [ ] Testar microfone interno/fone com fio, filtro de ruído e cancelamento de eco quando disponível.
- [ ] Confirmar DAVE negociado e estado de chaves no monitor; não aceitar fallback inseguro.
- [ ] Testar perda de Wi-Fi, reconexão, troca de canal, desligamento e saída da conta durante chamada.
- [ ] Fazer dez chamadas seguidas e uma de 30–60 minutos; observar cortes, atraso, crash, vazamento de RAM/VRAM e temperatura.
- [ ] Testar suspensão/retomada; se não for suportada, documentar. Não anunciar chamadas em segundo plano durante jogos.

## 7. Mídias
- [ ] Abrir imagens, zoom, GIFs, WebP, emojis, anexos e fotos; testar câmera/galeria para foto.
- [ ] Gravar mensagem de voz e reproduzir áudio recebido; testar pausa/controle de player conforme disponível.
- [ ] Reproduzir MP4 H.264 compatível, pausar, buscar, sair e repetir.
- [ ] Selecionar MP4 da galeria e de media/; enviar arquivo pequeno e próximo do limite suportado, conforme limites do servidor.
- [ ] Conferir progresso, interface exclusiva sem navegação normal, resultado de envio e recuperação em erro.
- [ ] Testar vídeo acima do limite e Wi-Fi interrompido; o app deve rejeitar/recuperar sem travar.
- [ ] Confirmar que nenhum arquivo original da galeria foi apagado.

## 8. Desempenho e estabilidade
- [ ] Monitorar FPS, CPU por núcleo, clocks, RAM/VRAM e temperatura disponíveis em repouso, chat e voz.
- [ ] Abrir vários canais com imagens/GIFs; rolar rapidamente e alternar conversas repetidamente.
- [ ] Abrir/fechar players e teclado repetidamente; verificar pequenos artefatos, texturas inválidas e memória após sair.
- [ ] Testar modo econômico, Wi-Fi instável e uso contínuo por pelo menos uma hora.
- [ ] Confirmar que app continua responsivo e não apresenta crescimento persistente de memória ou aquecimento anormal.

## 9. Atualizações e avisos (bloqueadores somente se anunciados como ativos)
- [ ] Confirmar que build sem chave não anuncia atualização/avisos remotos como operacionais.
- [ ] Em VPK isolado de teste, testar aviso válido, expiração, assinatura inválida, ausência de rede; confirmar aviso antes da autenticação, X e círculo.
- [ ] Configurar chaves definitivas separadas, nunca publicar chaves privadas, publicar aviso assinado e instalar VPK habilitado.
- [ ] Testar atualização assinada consecutiva, cancelamento, rejeição de assinatura/hash incorreto e recuperação; usar apenas ambiente de teste para falhas.
- [ ] Confirmar versão e preservação dos dados novos após update. Recursos incompatíveis devem exigir instalação manual.

## 10. Critério de publicação
- [ ] Confirmar estrela vazada/preenchida ao adicionar/remover favoritos, inclusive no menu de navegação.
- [ ] Confirmar que a distribuição preserva a pasta legada, inclusive se contiver arquivos de atualização. 
- [ ] Nenhum crash reproduzível, perda de sessão/dados novos, vazamento entre contas, microfone ativado indevidamente ou falha de autenticação crítica.
- [ ] Fluxos essenciais de instalação, login, chat, teclado e voz aprovados em hardware.
- [ ] Todas as falhas restantes documentadas; testes em outro aparelho/firmware quando possível.
- [ ] README, créditos/licenças, riscos do cliente não oficial, permissões, versões e limitações revisados.
- [ ] VPK correto, SHA-256 e SBOM verificados; release identificada como experimental/beta, não como cliente oficial.
- [ ] Go Live e videochamadas não são recursos prontos. Não testar como disponíveis nem prometer 480p/30 FPS antes de implementação e teste real; não contornar restrições do serviço.
- [ ] Conferir canal de suporte e procedimento de resposta a relatos de suspensão. Avisos remotos somente se ativados e validados.

**Decisão:** publicar beta apenas após todos os bloqueadores aplicáveis passarem. Se houver falha de credenciais, dados, autenticação, microfone, crash recorrente ou perda de integridade, interromper publicação e corrigir. Um teste verde de CI não substitui hardware.
