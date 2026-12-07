#pragma once

#include "ggml.h"
#include "ggml-backend.h"

#ifdef  __cplusplus
extern "C" {
#endif

#define GGML_STATICWEBGPU_NAME "StaticWebGPU"

// Needed for examples in ggml
GGML_BACKEND_API ggml_backend_t ggml_backend_staticwebgpu_init(void);

GGML_BACKEND_API ggml_backend_reg_t ggml_backend_staticwebgpu_reg(void);

#ifdef  __cplusplus
}
#endif
