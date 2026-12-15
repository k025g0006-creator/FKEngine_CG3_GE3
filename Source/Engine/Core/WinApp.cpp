#include "WinApp.h"

#include <mmsystem.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

#pragma comment(lib, "winmm.lib")

#ifdef USE_IMGUI
#include "ImGuiManager.h"
#endif

LRESULT CALLBACK WinApp::WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
#ifdef USE_IMGUI
	if (ImGuiManager::HandleWindowMessage(hwnd, msg, wparam, lparam))
	{
		return true;
	}
#endif

	switch (msg)
	{
	case WM_DROPFILES:
	{
		auto drop = reinterpret_cast<HDROP>(wparam);
		auto* window = reinterpret_cast<WinApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		POINT point{};
		RECT client{};
		if (window && window->acceptsDrops_ && DragQueryPoint(drop, &point) &&
			GetClientRect(hwnd, &client) && client.right > 0 && client.bottom > 0) {
			const auto count = DragQueryFileW(drop, UINT_MAX, nullptr, 0);
			for (UINT i = 0; i < count && window->droppedFiles_.size() < 256; ++i) {
				const UINT length = DragQueryFileW(drop, i, nullptr, 0);
				std::wstring path(length + 1, L'\0');
				if (!DragQueryFileW(drop, i, path.data(), length + 1)) { continue; }
				path.resize(length);
				window->droppedFiles_.push_back({std::move(path),
					float(point.x) * kClientWidth / client.right, float(point.y) * kClientHeight / client.bottom});
			}
		}
		DragFinish(drop);
		return 0;
	}
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}

	return DefWindowProc(hwnd, msg, wparam, lparam);
}

void WinApp::Initialize(const wchar_t* title)
{
	// FPS待機のsleep精度を上げるため、タイマー分解能を1msにする
	timerPeriodRaised_ = timeBeginPeriod(1) == TIMERR_NOERROR;

	wc_.lpfnWndProc = WindowProc;
	wc_.lpszClassName = L"CG02WindowClass";
	wc_.hInstance = GetModuleHandle(nullptr);
	wc_.hCursor = LoadCursor(nullptr, IDC_ARROW);
	RegisterClass(&wc_);

	// クライアント領域がkClientWidth x kClientHeightになるようにウィンドウサイズを補正
	RECT wrc = { 0, 0, kClientWidth, kClientHeight };
	AdjustWindowRect(&wrc, WS_OVERLAPPEDWINDOW, false);

	hwnd_ = CreateWindow(
		wc_.lpszClassName,
		title,
		WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT,
		CW_USEDEFAULT,
		wrc.right - wrc.left,
		wrc.bottom - wrc.top,
		nullptr,
		nullptr,
		wc_.hInstance,
		nullptr);

	SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
	ShowWindow(hwnd_, SW_SHOW);
}

void WinApp::AcceptFileDrops(bool enabled)
{
	acceptsDrops_ = enabled;
	DragAcceptFiles(hwnd_, enabled);
	if (!enabled) { droppedFiles_.clear(); }
}

void WinApp::Finalize()
{
	if (timerPeriodRaised_)
	{
		timeEndPeriod(1);
		timerPeriodRaised_ = false;
	}
	CloseWindow(hwnd_);
	UnregisterClass(wc_.lpszClassName, wc_.hInstance);
}

bool WinApp::ProcessMessage()
{
	MSG msg{};

	if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
	{
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}

	return msg.message == WM_QUIT;
}
