/**
 * @file onnx.h
 * @brief Collects the public ONNX model and optional inference interfaces.
 */

#ifndef XOS_ONNX_ONNX_H
#define XOS_ONNX_ONNX_H

#include "model.h"

#if defined(XOS_ONNX_HAS_RUNTIME)
#include "inference-request.h"
#include "session.h"
#include "tensor.h"
#endif

#endif
