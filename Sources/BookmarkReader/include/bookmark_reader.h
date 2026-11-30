#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 输入和返回值均为 UTF-8。空指针表示没有可保存的正文。 */
char *pb_read_page(const char *format, const char *title, const char *url,
                   const char *body, size_t length, int html);
void pb_free_page(char *page);
const char *pb_http_status(int status);
#ifdef __cplusplus
}
#endif
