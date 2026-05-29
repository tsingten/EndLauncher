#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

class D3D11Context
{
public:
	bool Initialize(HWND windowHandle);
	void Shutdown();

	void Resize(unsigned int width, unsigned int height);
	void BeginFrame(const float clearColor[4]) const;
	void EndFrame() const;

	[[nodiscard]] ID3D11Device* GetDevice() const noexcept;
	[[nodiscard]] ID3D11DeviceContext* GetDeviceContext() const noexcept;

private:
	bool CreateDeviceAndSwapChain(HWND windowHandle);
	bool CreateRenderTarget();
	void CleanupRenderTarget();

	HWND m_windowHandle = nullptr;
	Microsoft::WRL::ComPtr<ID3D11Device> m_device;
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_deviceContext;
	Microsoft::WRL::ComPtr<IDXGISwapChain> m_swapChain;
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_renderTargetView;
};
