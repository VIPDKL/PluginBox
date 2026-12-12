/* 语言表，键为中文原文 */
#ifndef PB_I18N_H
#define PB_I18N_H

#ifdef __cplusplus
extern "C" {
#endif

const char* tr(const char* key);
void i18n_set(int lang);
int  i18n_lang(void);
/* 语言显示名 */
const char* i18n_label(int lang);

#ifdef __cplusplus
}
#endif

#endif
