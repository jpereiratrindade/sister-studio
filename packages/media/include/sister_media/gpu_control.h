#pragma once

// C ABI for thin runtime bindings. A lease lives in the inference process itself.
#ifdef __cplusplus
extern "C" {
#endif
void* sister_gpu_acquire(const char* drm_root, const char* state_directory);
const char* sister_gpu_last_error(void);
int sister_gpu_step_begin(void* lease);
long long sister_gpu_step_end(void* lease);
int sister_gpu_resume(void* lease);
void sister_gpu_release(void* lease);
const char* sister_gpu_inventory(const char* drm_root);
#ifdef __cplusplus
}
#endif
