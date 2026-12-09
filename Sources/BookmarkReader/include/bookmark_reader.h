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
void pb_archive_fail(PBArchive *page, size_t index, const char *reason);
void pb_archive_fail_http(PBArchive *page, size_t index, int status);
void pb_archive_supply(PBArchive *page, size_t index, const char *final_url, const char *mime, const char *bytes,
                       size_t size);
/* finish 后记录排版用到的编号。明细的字符串归文档所有，须在释放文档前复制。 */
typedef struct { const char *name, *url, *reason; } PBResourceIssue;
void pb_archive_mark_used(PBArchive *page, size_t id);
size_t pb_archive_reference_count(const PBArchive *page);
int pb_archive_issue(const PBArchive *page, size_t id, PBResourceIssue *issue);
const char *pb_archive_usage_prefix(const PBArchive *page);
int pb_archive_needs_usage(const PBArchive *page);
enum PBUsageLayout { PB_WEBKIT_SCREEN, PB_CHROMIUM_SCREEN, PB_WINDOWS_SCREEN, PB_WINDOWS_PRINT };
char *pb_archive_usage_document(PBArchive *page, enum PBUsageLayout layout);
unsigned pb_archive_missing(const PBArchive *page);
/* Markdown 图片保存到新的相邻目录，HTML/PDF 的渲染输入始终使用内嵌资源。 */
char *pb_archive_finish(PBArchive *page, const char *directory, const char *image_folder);
void pb_free_page(char *page);
/* 返回的 JSON 由调用者用 pb_free_page 释放。正文检查失败时 text 和 next 均为空。 */
char *pb_ai_page(const char *url, const char *utf8, size_t length, int html);
char *pb_ai_chunks(const char *utf8, size_t length);
/* 0 逐段取证，1 单篇归纳和分类，2 对照各篇，3 核验结论，4 重写一条，5 确认共同问题的关系与对象。 */
const char *pb_ai_prompt(int stage);
/* 与各阶段提示相匹配的只读 JSON Schema 请求选项。 */
const char *pb_ai_response_format(int stage);
/* 用调用方已经逐篇核实的原词表述共同问题。返回 UTF-8 正文，用 pb_free_page 释放。 */
char *pb_ai_common_claim(const char *relation, const char *subject, const char *object);
/* 同一关系用于逐篇核验的单篇表述。内存约定相同。 */
char *pb_ai_common_check(const char *relation, const char *subject, const char *object);
/* 明说因果排序或唯一性时，原文须有相应强度的表述。evidence 为换行分隔的引文。 */
int pb_ai_strength_supported(const char *claim, const char *evidence);
const char *pb_http_status(int status);
#ifdef __cplusplus
}
#endif
