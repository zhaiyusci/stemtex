#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef STEMTEX_RENDERER_EXPORTS
#define STEMTEX_API __declspec(dllexport)
#else
#define STEMTEX_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct StemTeXConfig {
  const char *repo_root_utf8;
  const char *runtime_root_utf8;
  const char *texmf_root_utf8;
  const char *profile_root_utf8;
  const char *state_root_utf8;
  const char *renders_root_utf8;
  int request_timeout_ms;
  int xdvipdfmx_timeout_ms;
  double min_width_pt;
  double max_width_pt;
  double default_width_pt;
  /* 0 means no hot spare workers. Positive values are clamped internally. */
  int spare_worker_count;
  int auto_restart;
  int delete_intermediates;
  const char *worker_template_utf8;
} StemTeXConfig;

typedef enum StemTeXErrorCode {
  STEMTEX_OK = 0,
  STEMTEX_ERROR_INVALID_ARGUMENT,
  STEMTEX_ERROR_BAD_CONFIG,
  STEMTEX_ERROR_WORKER_STARTUP,
  STEMTEX_ERROR_WORKER_TIMEOUT,
  STEMTEX_ERROR_WORKER_RESTARTING,
  STEMTEX_ERROR_WORKER_BUSY,
  STEMTEX_ERROR_TEX_SNIPPET,
  STEMTEX_ERROR_XDVIPDFMX,
  STEMTEX_ERROR_CANCELLED,
  STEMTEX_ERROR_FILESYSTEM,
  STEMTEX_ERROR_INTERNAL,
  STEMTEX_ERROR_DVISVGM = 12
} StemTeXErrorCode;

typedef enum StemTeXRenderOutcomeCode {
  STEMTEX_RENDER_OUTCOME_OK = 0,
  STEMTEX_RENDER_OUTCOME_RECOVERABLE = 1,
  STEMTEX_RENDER_OUTCOME_INVALID_ARGUMENT = 100,
  STEMTEX_RENDER_OUTCOME_BAD_CONFIG = 101,
  STEMTEX_RENDER_OUTCOME_WORKER_STARTUP = 102,
  STEMTEX_RENDER_OUTCOME_WORKER_TIMEOUT = 103,
  STEMTEX_RENDER_OUTCOME_WORKER_RESTARTING = 104,
  STEMTEX_RENDER_OUTCOME_WORKER_BUSY = 105,
  STEMTEX_RENDER_OUTCOME_TEX_SNIPPET = 106,
  STEMTEX_RENDER_OUTCOME_XDVIPDFMX = 107,
  STEMTEX_RENDER_OUTCOME_CANCELLED = 108,
  STEMTEX_RENDER_OUTCOME_FILESYSTEM = 109,
  STEMTEX_RENDER_OUTCOME_INTERNAL = 110,
  STEMTEX_RENDER_OUTCOME_DVISVGM = 111
} StemTeXRenderOutcomeCode;

typedef enum StemTeXOutputFormat {
  STEMTEX_OUTPUT_PDF = 0,
  STEMTEX_OUTPUT_SVG = 1
} StemTeXOutputFormat;

typedef enum StemTeXRendererStatus {
  STEMTEX_STATUS_STARTING = 0,
  STEMTEX_STATUS_READY,
  STEMTEX_STATUS_RENDERING,
  STEMTEX_STATUS_RESTARTING,
  STEMTEX_STATUS_DEAD
} StemTeXRendererStatus;

typedef enum StemTeXRenderStage {
  STEMTEX_STAGE_IDLE = 0,
  STEMTEX_STAGE_QUEUED,
  STEMTEX_STAGE_TYPESETTING,
  STEMTEX_STAGE_CONVERTING,
  STEMTEX_STAGE_REBUILDING,
  STEMTEX_STAGE_STOPPING
} StemTeXRenderStage;

typedef struct StemTeXRenderResult {
  char *request_id_utf8;
  char *pdf_path_utf8;
  char *summary_json_utf8;
  StemTeXRenderOutcomeCode outcome_code;
  int issue_flags;
  char *outcome_message_utf8;
} StemTeXRenderResult;

typedef struct StemTeXPdfBytes {
  unsigned char *data;
  size_t size;
} StemTeXPdfBytes;

typedef struct StemTeXOutputBytes {
  unsigned char *data;
  size_t size;
} StemTeXOutputBytes;

typedef struct StemTeXRenderOutputResult {
  char *request_id_utf8;
  char *output_path_utf8;
  char *output_format_utf8;
  char *summary_json_utf8;
  StemTeXRenderOutcomeCode outcome_code;
  int issue_flags;
  char *outcome_message_utf8;
} StemTeXRenderOutputResult;

typedef struct StemTeXEngineSnapshot {
  StemTeXRendererStatus status;
  StemTeXRenderStage stage;
  int primary_ready;
  int spare_ready;
  int spare_target;
  int spare_rebuilding;
  int async_running;
  int async_pending;
  uint64_t running_job_id;
  uint64_t pending_job_id;
  StemTeXErrorCode last_error;
} StemTeXEngineSnapshot;

typedef struct StemTeXRenderer StemTeXRenderer;

typedef void (*StemTeXRenderCallback)(uint64_t job_id, int ok, const StemTeXRenderResult *result,
                                      StemTeXErrorCode error_code, const char *error_utf8, void *user_data);

typedef enum StemTeXStartupStage {
  STEMTEX_STARTUP_VALIDATING = 0,
  /* Reserved for ABI compatibility; current startup has no separate format check. */
  STEMTEX_STARTUP_CHECKING_FORMAT,
  STEMTEX_STARTUP_GENERATING_FORMAT,
  STEMTEX_STARTUP_LOADING_PROFILE,
  STEMTEX_STARTUP_STARTING_WORKER,
  STEMTEX_STARTUP_READY,
  /* Appended to preserve the numeric values of the existing ABI stages. */
  STEMTEX_STARTUP_GENERATING_PROFILE_XDV
} StemTeXStartupStage;

typedef void (*StemTeXStartupProgressCallback)(StemTeXStartupStage stage, const char *message_utf8,
                                               void *user_data);

/* One live native renderer per process. A second creation reports STEMTEX_ERROR_WORKER_BUSY. */
STEMTEX_API StemTeXRenderer *stemtex_renderer_create(const StemTeXConfig *config, StemTeXErrorCode *error_code,
                                                     char **error_utf8);
STEMTEX_API StemTeXRenderer *stemtex_renderer_create_with_progress(
    const StemTeXConfig *config, StemTeXStartupProgressCallback progress_callback, void *progress_user_data,
    StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render(StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt,
                                            StemTeXRenderResult *result, StemTeXErrorCode *error_code,
                                            char **error_utf8);
STEMTEX_API int stemtex_renderer_render_with_font_size(StemTeXRenderer *renderer, const char *snippet_utf8,
                                                       double width_pt, double font_size_pt,
                                                       StemTeXRenderResult *result,
                                                       StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_pdf_bytes(StemTeXRenderer *renderer, const char *snippet_utf8,
                                                      double width_pt, StemTeXPdfBytes *pdf,
                                                      StemTeXRenderResult *result, StemTeXErrorCode *error_code,
                                                      char **error_utf8);
STEMTEX_API int stemtex_renderer_render_pdf_bytes_with_font_size(
    StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt, double font_size_pt, StemTeXPdfBytes *pdf,
    StemTeXRenderResult *result, StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_output(StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt,
                                               StemTeXOutputFormat format, StemTeXRenderOutputResult *result,
                                               StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_output_with_font_size(
    StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt, double font_size_pt,
    StemTeXOutputFormat format, StemTeXRenderOutputResult *result, StemTeXErrorCode *error_code, char **error_utf8);
/* Fixed-width block with automatic content height and minimum first/last text
 * line metrics from the selected font's strut. Display math keeps natural
 * spacing. Retains the profile's preview border. Old render APIs are unchanged.
 * Free result with stemtex_renderer_free_output_result, as for render_output.
 */
STEMTEX_API int stemtex_renderer_render_block(
    StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt, double font_size_pt,
    StemTeXOutputFormat format, StemTeXRenderOutputResult *result, StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_output_bytes(StemTeXRenderer *renderer, const char *snippet_utf8,
                                                     double width_pt, StemTeXOutputFormat format,
                                                     StemTeXOutputBytes *bytes, StemTeXRenderOutputResult *result,
                                                     StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_output_bytes_with_font_size(
    StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt, double font_size_pt,
    StemTeXOutputFormat format, StemTeXOutputBytes *bytes, StemTeXRenderOutputResult *result,
    StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_async(StemTeXRenderer *renderer, const char *snippet_utf8, double width_pt,
                                                  uint64_t *job_id, StemTeXRenderCallback callback, void *user_data,
                                                  StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_render_async_with_font_size(StemTeXRenderer *renderer, const char *snippet_utf8,
                                                             double width_pt, double font_size_pt, uint64_t *job_id,
                                                             StemTeXRenderCallback callback, void *user_data,
                                                             StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_restart(StemTeXRenderer *renderer, StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_renderer_cancel_current(StemTeXRenderer *renderer, StemTeXErrorCode *error_code,
                                                char **error_utf8);
STEMTEX_API StemTeXRendererStatus stemtex_renderer_status(StemTeXRenderer *renderer);
STEMTEX_API int stemtex_renderer_engine_snapshot(StemTeXRenderer *renderer, StemTeXEngineSnapshot *snapshot);
STEMTEX_API StemTeXErrorCode stemtex_renderer_last_error_code(StemTeXRenderer *renderer);
STEMTEX_API StemTeXRenderOutcomeCode stemtex_renderer_last_outcome_code(StemTeXRenderer *renderer);
STEMTEX_API int stemtex_renderer_last_issue_flags(StemTeXRenderer *renderer);
STEMTEX_API char *stemtex_renderer_last_outcome_message(StemTeXRenderer *renderer);
STEMTEX_API char *stemtex_renderer_get_log_tail(StemTeXRenderer *renderer, int max_bytes);
STEMTEX_API const char *stemtex_renderer_version(void);
STEMTEX_API const char *stemtex_renderer_abi_version(void);
STEMTEX_API char *stemtex_renderer_runtime_version(StemTeXRenderer *renderer);
STEMTEX_API char *stemtex_renderer_profile_info_json(const char *profile_root_utf8, StemTeXErrorCode *error_code,
                                                     char **error_utf8);
STEMTEX_API int stemtex_renderer_validate_config(const StemTeXConfig *config, StemTeXErrorCode *error_code,
                                                 char **diagnostics_utf8);
STEMTEX_API int stemtex_renderer_clear_profile_caches(const StemTeXConfig *config,
                                                      StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API int stemtex_refresh_font_cache(const char *runtime_root_utf8, const char *profile_root_utf8,
                                           StemTeXErrorCode *error_code, char **error_utf8);
STEMTEX_API void stemtex_renderer_free_result(StemTeXRenderResult *result);
STEMTEX_API void stemtex_renderer_free_pdf_bytes(StemTeXPdfBytes *pdf);
STEMTEX_API void stemtex_renderer_free_output_result(StemTeXRenderOutputResult *result);
STEMTEX_API void stemtex_renderer_free_output_bytes(StemTeXOutputBytes *bytes);
STEMTEX_API void stemtex_renderer_free_string(char *value);
STEMTEX_API void stemtex_renderer_destroy(StemTeXRenderer *renderer);

#ifdef __cplusplus
}
#endif
