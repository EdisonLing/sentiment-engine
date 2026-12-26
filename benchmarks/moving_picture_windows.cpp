// SPDX-License-Identifier: GPL-2.0-or-later

#include "moving_picture.hpp"

#include <windows.h>

#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <stdexcept>
#include <vector>

namespace sentiment::benchmark {

namespace {

using Microsoft::WRL::ComPtr;

// what is needed to draw rectangles in the window
struct Canvas {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext1> context;
    ComPtr<IDXGISwapChain1> swap_chain;
};

// sets up drawing in the window; false if the graphics card can't
bool open_canvas(HWND window, Canvas& canvas)
{
    ComPtr<ID3D11DeviceContext> context;
    if (FAILED(::D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                   &canvas.device, nullptr, &context)) ||
        FAILED(context.As(&canvas.context))) {
        return false;
    }
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(canvas.device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        return false;
    }
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 2;
    // draws straight to the screen, as a game does. it needs two buffers
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    return SUCCEEDED(factory->CreateSwapChainForHwnd(canvas.device.Get(), window, &description, nullptr, nullptr,
                                                     &canvas.swap_chain));
}

// draws the stripes at this offset and waits for the monitor's next picture; false if it can't. two
// dark colours that are close to each other, so nothing flashes
bool draw_stripes(const Canvas& canvas, const platform::DesktopArea& monitor, int offset)
{
    constexpr int kStripe = 160;
    constexpr float kBack[] = {0.10f, 0.12f, 0.20f, 1.0f};
    constexpr float kFront[] = {0.16f, 0.24f, 0.34f, 1.0f};
    ComPtr<ID3D11Texture2D> buffer;
    ComPtr<ID3D11RenderTargetView> target;
    if (FAILED(canvas.swap_chain->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
        FAILED(canvas.device->CreateRenderTargetView(buffer.Get(), nullptr, &target))) {
        return false;
    }
    std::vector<D3D11_RECT> stripes;
    for (int x = offset % (2 * kStripe) - 2 * kStripe; x < monitor.width; x += 2 * kStripe) {
        stripes.push_back({x, 0, x + kStripe, monitor.height});
    }
    canvas.context->ClearRenderTargetView(target.Get(), kBack);
    canvas.context->ClearView(target.Get(), kFront, stripes.data(), static_cast<UINT>(stripes.size()));
    return SUCCEEDED(canvas.swap_chain->Present(1, 0));
}

} // namespace

// returns once the stripes are there
MovingPicture::MovingPicture(const platform::DesktopArea& monitor)
    : thread_{[this, monitor] { run(monitor); }}
{
    state_.wait(State::starting);
    if (state_ == State::failed) {
        thread_.join();
        throw std::runtime_error{"the moving picture can't be shown"};
    }
}

// the thread closes the window
MovingPicture::~MovingPicture()
{
    stop_ = true;
    thread_.join();
}

// a window belongs to the thread that made it, so all of it happens here
void MovingPicture::run(platform::DesktopArea monitor)
{
    const auto tell = [this](State state) {
        state_ = state;
        state_.notify_all();
    };
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = ::DefWindowProcW;
    window_class.hInstance = ::GetModuleHandleW(nullptr);
    window_class.lpszClassName = L"SentimentMovingPicture";
    ::RegisterClassW(&window_class);
    // not layered, as the stripes of a layered window never showed. so it takes the clicks, and ignores them
    const HWND window =
        ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT, L"SentimentMovingPicture",
                          L"Capture benchmark", WS_POPUP, monitor.left, monitor.top, monitor.width, monitor.height, nullptr,
                          nullptr, window_class.hInstance, nullptr);
    {
        Canvas canvas;
        if (window == nullptr || !open_canvas(window, canvas) || !draw_stripes(canvas, monitor, 0)) {
            tell(State::failed);
        } else {
            ::ShowWindow(window, SW_SHOWNOACTIVATE);
            tell(State::shown);
            for (int offset = 0; !stop_ && draw_stripes(canvas, monitor, offset); offset += 2) {
                MSG message;
                while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    ::DispatchMessageW(&message);
                }
            }
        }
    }
    if (window != nullptr) {
        ::DestroyWindow(window);
    }
}

} // namespace sentiment::benchmark
