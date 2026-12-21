/**
 * @file directx-tracer.h
 * @brief Share Windows adapter discovery and bytecode within the Direct3D trace backend.
 */

#ifndef NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_DIRECTX_TRACER_H
#define NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_DIRECTX_TRACER_H

#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Translate a failing HRESULT into a categorized trace error.
 * @param status Result from a Direct3D operation.
 * @param operation Diagnostic label.
 * @throws TraceException When status indicates failure.
 */
void RequireDirectX(HRESULT status, const char* operation);

/**
 * @brief Acquire a DXGI factory for this adapter enumeration.
 * @return Owned factory.
 * @throws TraceException On factory creation failure.
 */
[[nodiscard]] Microsoft::WRL::ComPtr<IDXGIFactory1> OpenTraceDxgi();

/**
 * @brief Retrieve a DXGI adapter by native index.
 * @param factory Active enumeration.
 * @param index DXGI ordinal.
 * @return Adapter or an empty handle at the end.
 * @throws TraceException On a DXGI error.
 */
[[nodiscard]] Microsoft::WRL::ComPtr<IDXGIAdapter1> FindTraceDxgiAdapter(
    IDXGIFactory1& factory,
    unsigned       index);

/**
 * @brief Convert an adapter name to UTF-8.
 * @param name Null-terminated DXGI name.
 * @return Owned device label.
 */
[[nodiscard]] std::string TraceDxgiName(const wchar_t* name);

/**
 * @brief Obtain the shared Windows compute kernel.
 * @param path Select path integration or standalone triangle queries.
 * @return Immutable SM5 bytecode retained through process shutdown.
 * @throws std::runtime_error For compiler or shader errors.
 */
[[nodiscard]] const Microsoft::WRL::ComPtr<ID3DBlob>& DirectXTraceBytecode(bool path);

}

#endif
