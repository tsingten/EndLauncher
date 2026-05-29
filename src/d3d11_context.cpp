#include "d3d11_context.h"

#include <array>

namespace
{
	constexpr D3D_FEATURE_LEVEL kFeatureLevels[] = {
		D3D_FEATURE_LEVEL_11_1,
		D3D_FEATURE_LEVEL_11_0,
		D3D_FEATURE_LEVEL_10_1,
		D3D_FEATURE_LEVEL_10_0,
	};
}

bool D3D11Context::Initialize(HWND windowHandle)
{
	m_windowHandle = windowHandle;

	if (!CreateDeviceAndSwapChain(windowHandle))
	{
		Shutdown();
		return false;
	}

	return CreateRenderTarget();
}

void D3D11Context::Shutdown()
{
	CleanupRenderTarget();

	if (m_swapChain != nullptr)
	{
		m_swapChain->SetFullscreenState(FALSE, nullptr);
	}

	m_swapChain.Reset();
	m_deviceContext.Reset();
	m_device.Reset();
	m_windowHandle = nullptr;
}

void D3D11Context::Resize(unsigned int width, unsigned int height)
{
	if (m_swapChain == nullptr || width == 0 || height == 0)
	{
		return;
	}

	CleanupRenderTarget();
	m_deviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	m_swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
	CreateRenderTarget();
}

void D3D11Context::BeginFrame(const float clearColor[4]) const
{
	ID3D11RenderTargetView* renderTargetView = m_renderTargetView.Get();
	m_deviceContext->OMSetRenderTargets(1, &renderTargetView, nullptr);
	m_deviceContext->ClearRenderTargetView(renderTargetView, clearColor);
}

void D3D11Context::EndFrame() const
{
	m_swapChain->Present(1, 0);
}

ID3D11Device* D3D11Context::GetDevice() const noexcept
{
	return m_device.Get();
}

ID3D11DeviceContext* D3D11Context::GetDeviceContext() const noexcept
{
	return m_deviceContext.Get();
}

bool D3D11Context::CreateDeviceAndSwapChain(HWND windowHandle)
{
	DXGI_SWAP_CHAIN_DESC swapChainDescription{};
	swapChainDescription.BufferCount = 2;
	swapChainDescription.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swapChainDescription.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapChainDescription.OutputWindow = windowHandle;
	swapChainDescription.SampleDesc.Count = 1;
	swapChainDescription.Windowed = TRUE;
	swapChainDescription.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

	unsigned int createDeviceFlags = 0;
#ifdef _DEBUG
	createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

	D3D_FEATURE_LEVEL featureLevel{};
	HRESULT result = D3D11CreateDeviceAndSwapChain(
		nullptr,
		D3D_DRIVER_TYPE_HARDWARE,
		nullptr,
		createDeviceFlags,
		kFeatureLevels,
		static_cast<UINT>(std::size(kFeatureLevels)),
		D3D11_SDK_VERSION,
		&swapChainDescription,
		m_swapChain.GetAddressOf(),
		m_device.GetAddressOf(),
		&featureLevel,
		m_deviceContext.GetAddressOf());

	if (result == E_INVALIDARG)
	{
		result = D3D11CreateDeviceAndSwapChain(
			nullptr,
			D3D_DRIVER_TYPE_HARDWARE,
			nullptr,
			createDeviceFlags,
			kFeatureLevels + 1,
			static_cast<UINT>(std::size(kFeatureLevels) - 1),
			D3D11_SDK_VERSION,
			&swapChainDescription,
			m_swapChain.GetAddressOf(),
			m_device.GetAddressOf(),
			&featureLevel,
			m_deviceContext.GetAddressOf());
	}

	return SUCCEEDED(result);
}

bool D3D11Context::CreateRenderTarget()
{
	Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
	if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()))))
	{
		return false;
	}

	if (FAILED(m_device->CreateRenderTargetView(backBuffer.Get(), nullptr, m_renderTargetView.GetAddressOf())))
	{
		return false;
	}

	D3D11_TEXTURE2D_DESC backBufferDescription{};
	backBuffer->GetDesc(&backBufferDescription);

	D3D11_VIEWPORT viewport{};
	viewport.TopLeftX = 0.0f;
	viewport.TopLeftY = 0.0f;
	viewport.Width = static_cast<float>(backBufferDescription.Width);
	viewport.Height = static_cast<float>(backBufferDescription.Height);
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;
	m_deviceContext->RSSetViewports(1, &viewport);

	return true;
}

void D3D11Context::CleanupRenderTarget()
{
	m_renderTargetView.Reset();
}
