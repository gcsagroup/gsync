#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 每个文档独立使用。提供样式表后，待下载列表可能增加字体、图片和嵌套样式。 */
typedef struct PBArchive PBArchive;
PBArchive *pb_archive_new(const char *format, const char *title, const char *url, const char *body, size_t length,
                          int html);
void pb_archive_free(PBArchive *page);
size_t pb_archive_count(const PBArchive *page);
const char *pb_archive_url(const PBArchive *page, size_t index);
int pb_archive_accepts_url(const char *document, const char *resource);
void pb_archive_supply(PBArchive *page, size_t index, const char *final_url, const char *mime, const char *bytes,
                       size_t size);
/* finish 后读取确定缺失的正文图片数。样式失败时，另验证排版实际使用的编号。 */
const char *pb_archive_usage_prefix(const PBArchive *page);
int pb_archive_needs_usage(const PBArchive *page);
enum PBUsageLayout { PB_WEBKIT_SCREEN, PB_CHROMIUM_SCREEN, PB_WINDOWS_SCREEN, PB_WINDOWS_PRINT };
char *pb_archive_usage_document(PBArchive *page, enum PBUsageLayout layout);
unsigned pb_archive_missing(const PBArchive *page);
/* Markdown 图片保存到新的相邻目录，HTML/PDF 的渲染输入始终使用内嵌资源。 */
char *pb_archive_finish(PBArchive *page, const char *directory, const char *image_folder);
void pb_free_page(char *page);
const char *pb_http_status(int status);
#ifdef __cplusplus
}
#endif
