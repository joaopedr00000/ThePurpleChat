from pathlib import Path
main=Path("src/main.c").read_text()
installer=Path("src/party_lab/installer.c").read_text()
ui=Path("src/ui/browser.c").read_text()
voice=Path("src/voice/voice.c").read_text()
assert "party_installer_screen(" not in main
assert "if(party_installer_enabled())bg_screen();" in main
assert "if(!force)return;" in installer
assert "if(!force&&stat_path(OPTIN)" not in installer
assert ui.count("party_installer_screen(1)")==1
assert "else if(id==SA_PARTY_INSTALL)" in ui
assert "return voice_media_ready()?2:1;" in voice
assert "s_dave&&dave_established(s_dave)&&s_dave_ver>=1" in voice
assert "if(!muted&&(voice_deafened()||!voice_media_ready()))return;" in voice
print("E2EE indicator / optional installer source regression checks passed")
