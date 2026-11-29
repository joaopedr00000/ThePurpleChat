#ifndef VD_I18N_H
#define VD_I18N_H
#define VD_LANG_COUNT 19
const char *vd_lang_name(int index);
const char *vd_translate(int lang,const char *en,const char *pt);
#endif
