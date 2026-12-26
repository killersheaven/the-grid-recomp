// Windows: a Win32 window painted with GDI, raw mouse input and XInput pads.

#ifdef _WIN32

#include "frontend.h"
#include "presenter.h"

#include <algorithm>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

namespace {

bitmap_rgb32 g_view;
HWND g_hwnd = nullptr;
std::mutex g_view_mx;
controls *g_ctl = nullptr;
bool g_captured = false;
frontend::aspect g_aspect = frontend::ASPECT_43;
bool g_full = false;
WINDOWPLACEMENT g_place = { sizeof(WINDOWPLACEMENT), 0, 0, {}, {}, {} };

// the mouse aims only while captured: click the window to start, Esc to let go
void capture(HWND h, bool on)
{
	if (on == g_captured)
		return;
	g_captured = on;
	ShowCursor(!on);
	RECT r;
	GetClientRect(h, &r);
	MapWindowPoints(h, nullptr, reinterpret_cast<POINT *>(&r), 2);
	ClipCursor(on ? &r : nullptr);
	if (!on)
		g_ctl->release_all();
}

void draw_overlay(HDC dc, const RECT &r)
{
	if (!g_ctl || !g_ctl->overlay)
		return;
	int s = std::max<int>(24, r.bottom / 12), x0 = (r.right - s * 3) / 2, y0 = (r.bottom - s * 4) / 2;
	HFONT f = CreateFontA(s * 2 / 3, 0, 0, 0, FW_BOLD, 0, 0, 0, 0, 0, 0, 0, 0, "Arial");
	HGDIOBJ old = SelectObject(dc, f);
	SetBkMode(dc, TRANSPARENT);
	for (int i = 0; i < 12; i++)
	{
		RECT c = { x0 + i % 3 * s, y0 + i / 3 * s, x0 + (i % 3 + 1) * s - 2, y0 + (i / 3 + 1) * s - 2 };
		bool sel = i == g_ctl->cursor;
		HBRUSH b = CreateSolidBrush(sel ? RGB(230, 190, 30) : RGB(20, 40, 25));
		FillRect(dc, &c, b);
		DeleteObject(b);
		SetTextColor(dc, sel ? RGB(0, 0, 0) : RGB(230, 230, 230));
		DrawTextA(dc, controls::overlay_label(i), -1, &c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	}
	SelectObject(dc, old);
	DeleteObject(f);
}

// Windows 11 runs a program whose window isn't in front in "efficiency mode"
// (slower cores and clocks, coarse timers): a background window drew a busy
// scene at --scale 2 in 19.5 ms a frame against 15 headless. Opt out, as games do.
void no_power_throttling()
{
	struct throttling { ULONG version, control_mask, state_mask; };
	const int process_power_throttling = 4;     // PROCESS_INFORMATION_CLASS
	using set_info = BOOL(WINAPI *)(HANDLE, int, LPVOID, DWORD);
	auto set = (set_info)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
	if (!set)
		return;
	throttling t = { 1, 0x1 | 0x4, 0 };         // execution speed, timer resolution: never throttle
	set(GetCurrentProcess(), process_power_throttling, &t, sizeof t);
}

// Without this, Windows draws the window at 96 dpi and blows it up to the
// screen's scaling (175% on a 2560x1600 laptop), blurring every --scale
void dpi_aware()
{
	using set_ctx = BOOL(WINAPI *)(HANDLE);
	auto set = (set_ctx)(void *)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
	if (!set || !set(HANDLE(-4)))     // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
		SetProcessDPIAware();
}

// where the picture goes in the window
RECT picture_place(const RECT &all)
{
	if (g_aspect == frontend::ASPECT_STRETCH)
		return all;
	int aw = g_aspect == frontend::ASPECT_43 ? 4 : 512, ah = g_aspect == frontend::ASPECT_43 ? 3 : 400;
	int w = std::min<int>(all.right, MulDiv(all.bottom, aw, ah)), hh = std::min<int>(all.bottom, MulDiv(all.right, ah, aw));
	return { (all.right - w) / 2, (all.bottom - hh) / 2, (all.right - w) / 2 + w, (all.bottom - hh) / 2 + hh };
}

void point(HWND h, LPARAM l, bool click)
{
	RECT all;
	GetClientRect(h, &all);
	RECT r = picture_place(all);
	if (r.right > r.left && r.bottom > r.top)
		g_ctl->point(float(GET_X_LPARAM(l) - r.left) / float(r.right - r.left), float(GET_Y_LPARAM(l) - r.top) / float(r.bottom - r.top), click);
}

void paint(HWND h, HDC dc)
{
	std::lock_guard<std::mutex> lock(g_view_mx);
	if (g_view.w <= 0)
		return;
	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
	bi.bmiHeader.biWidth = g_view.w;
	bi.bmiHeader.biHeight = -g_view.h;
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	RECT all;
	GetClientRect(h, &all);
	RECT r = picture_place(all);
	if (g_aspect != frontend::ASPECT_STRETCH)
	{
		HBRUSH black = HBRUSH(GetStockObject(BLACK_BRUSH));
		for (RECT b : { RECT{ 0, 0, all.right, r.top }, RECT{ 0, r.bottom, all.right, all.bottom },
				RECT{ 0, r.top, r.left, r.bottom }, RECT{ r.right, r.top, all.right, r.bottom } })
			if (b.right > b.left && b.bottom > b.top)
				FillRect(dc, &b, black);
	}
	int w = r.right - r.left, hh = r.bottom - r.top;
	// a whole multiple of the picture: whole pixels, so the 2D layer stays sharp;
	// any other size (shrinking a high --scale, or 1.5x): average, not jaggies
	if (w % g_view.w || hh % g_view.h || w != hh / g_view.h * g_view.w)
	{
		SetStretchBltMode(dc, HALFTONE);
		SetBrushOrgEx(dc, 0, 0, nullptr);
	}
	else
		SetStretchBltMode(dc, COLORONCOLOR);
	StretchDIBits(dc, r.left, r.top, w, hh, 0, 0, g_view.w, g_view.h, g_view.data.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
	draw_overlay(dc, all);
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	switch (m)
	{
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(h, &ps);
		paint(h, dc);
		EndPaint(h, &ps);
		return 0;
	}
	case WM_SYSCHAR:
		return 0;       // no beep for Alt + Enter
	case WM_SIZE:
		InvalidateRect(h, nullptr, FALSE);
		break;
	case WM_ERASEBKGND:
		return 1;
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		if (w == VK_ESCAPE)
			capture(h, false);
		if (m == WM_SYSKEYDOWN && w == VK_RETURN)
		{
			if (g_ctl && !(l & (1 << 30)))
				g_ctl->key(VK_F11, true);
			return 0;
		}
		if (g_ctl && !(l & (1 << 30)))
			g_ctl->key(int(w), true);
		if (m == WM_SYSKEYDOWN)
			break;
		return 0;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		if (g_ctl)
			g_ctl->key(int(w), false);
		if (m == WM_SYSKEYUP)
			break;
		return 0;
	case WM_MOUSEMOVE:
		if (g_ctl && !g_captured)
			point(h, l, false);
		break;
	case WM_MOUSEWHEEL:
		if (g_ctl && g_ctl->grab)
			g_ctl->pointer.wheel += GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1;
		return 0;
	case WM_LBUTTONDOWN:
		if (g_ctl && g_ctl->grab)       // on a menu the pointer stays free
		{
			point(h, l, true);
			g_ctl->key(1, true);
			return 0;
		}
		if (!g_captured)
		{
			capture(h, true);       // this click only captures
			if (g_ctl)
				g_ctl->key(controls::TAP, true);
			return 0;
		}
		[[fallthrough]];
	case WM_RBUTTONDOWN:
	case WM_MBUTTONDOWN:
	case WM_LBUTTONUP:
	case WM_RBUTTONUP:
	case WM_MBUTTONUP:
		if (g_ctl && (g_captured || g_ctl->grab))
		{
			int vk = (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) ? 1 : (m == WM_RBUTTONDOWN || m == WM_RBUTTONUP) ? 2 : 4;
			g_ctl->key(vk, m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN);
		}
		return 0;
	case WM_INPUT:
		if (g_ctl && g_captured)
		{
			RAWINPUT ri;
			UINT n = sizeof ri;
			if (GetRawInputData(HRAWINPUT(l), RID_INPUT, &ri, &n, sizeof(RAWINPUTHEADER)) != UINT(-1)
				&& ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
				g_ctl->mouse(ri.data.mouse.lLastX, ri.data.mouse.lLastY);
		}
		break;
	case WM_KILLFOCUS:
		if (g_ctl)
		{
			capture(h, false);
			g_ctl->release_all();
		}
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcA(h, m, w, l);
}

presenter g_pres;
bool g_shown_background = false;

}

// XInput comes with Windows; loaded by hand so a PC without it still starts
void frontend::read_pad(pad_state &p)
{
	struct state { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
	typedef DWORD (WINAPI *get_state)(DWORD, state *);
	static get_state get = [] {
		HMODULE m = LoadLibraryExA("xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!m)
			m = LoadLibraryExA("xinput9_1_0.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return m ? reinterpret_cast<get_state>(reinterpret_cast<void *>(GetProcAddress(m, "XInputGetState"))) : nullptr;
	}();
	static int slot = 0, wait = 0;
	if (!get || (!p.connected && wait-- > 0))
		return;
	state s = {};
	bool ok = get(slot, &s) == 0;
	for (int i = 0; !ok && i < 4; i++)
		if (get(i, &s) == 0)
		{
			ok = true;
			slot = i;
		}
	if (!ok)
	{
		p = {};
		wait = 60;      // looking for a missing pad is slow; once a second is enough
		return;
	}
	auto ax = [](SHORT v) { return std::max(-1.0f, v / 32767.0f); };
	p = { true, s.buttons, ax(s.lx), ax(s.ly), ax(s.rx), ax(s.ry), s.lt / 255.0f, s.rt / 255.0f };
}

// std::this_thread::sleep_until wakes on the system tick (15.6 ms unless some
// program asks for less), far too coarse to put up pictures 8.75 ms apart. A
// high-resolution waitable timer (Windows 10 1803 on) gets within about half a
// millisecond, even for a window in the background; the rest is a short spin.
void frontend::sleep_until(clock::time_point when)
{
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
	thread_local HANDLE timer = [] {
		HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		return t ? t : CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
	}();
	auto left = when - clock::now();
	if (timer && left > std::chrono::microseconds(700))
	{
		LARGE_INTEGER due;
		due.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(left - std::chrono::microseconds(500)).count() / 100;
		if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
			WaitForSingleObject(timer, INFINITE);
	}
	else if (!timer)
		std::this_thread::sleep_until(when);
	while (clock::now() < when)
		std::this_thread::yield();
}

void frontend::prepare()
{
	no_power_throttling();      // windowed or not: timings from headless runs mean something too
}

bool frontend::open(controls &ctl, zeus2_video *video, const char *title, bool background)
{
	WNDCLASSA wc = {};
	wc.lpfnWndProc = wndproc;
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = "zeus2host";
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hIcon = LoadIconA(wc.hInstance, MAKEINTRESOURCEA(1)); // build_lifted_host.py --icon; none is fine
	RegisterClassA(&wc);
	// a 4:3 window, a whole multiple of 400 lines high, as big as fits on the screen
	dpi_aware();
	RECT work;
	SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
	int k = 8;
	RECT r;
	for (;; k--)
	{
		r = { 0, 0, 1600 * k / 3, 400 * k };
		AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
		if (k == 1 || (r.right - r.left <= work.right - work.left && r.bottom - r.top <= work.bottom - work.top))
			break;
	}
	HWND hwnd = g_hwnd = CreateWindowA("zeus2host", title, WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
	if (!hwnd)
		return false;
	g_ctl = &ctl;
	RAWINPUTDEVICE rid = { 1, 2, 0, hwnd };     // mouse movement
	RegisterRawInputDevices(&rid, 1, sizeof rid);
	ShowWindow(hwnd, background ? SW_SHOWNOACTIVATE : SW_SHOW);
	g_shown_background = background;
	if (video)
	{
		g_pres.video = video;
		g_pres.show = [](bitmap_rgb32 &b) {
			{
				std::lock_guard<std::mutex> lock(g_view_mx);
				std::swap(g_view, b);
			}
			HDC dc = GetDC(g_hwnd);
			paint(g_hwnd, dc);
			ReleaseDC(g_hwnd, dc);
		};
		g_pres.start();
	}
	return true;
}

const bool frontend::has_window = true;
const bool frontend::has_touch = false;
void frontend::set_video(zeus2_video *video) { g_pres.set_video(video); }

void frontend::set_view(aspect a, bool fullscreen)
{
	{
		std::lock_guard<std::mutex> lock(g_view_mx);
		g_aspect = a;
	}
	fullscreen = fullscreen && !g_shown_background;     // a test window stays out of the way
	if (fullscreen != g_full)
	{
		capture(g_hwnd, false);
		LONG_PTR style = GetWindowLongPtrA(g_hwnd, GWL_STYLE);
		if (fullscreen)
		{
			MONITORINFO mi = {};
			mi.cbSize = sizeof mi;
			GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
			GetWindowPlacement(g_hwnd, &g_place);
			SetWindowLongPtrA(g_hwnd, GWL_STYLE, (style & ~LONG_PTR(WS_OVERLAPPEDWINDOW)) | WS_POPUP);
			SetWindowPos(g_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
				mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
		}
		else
		{
			SetWindowLongPtrA(g_hwnd, GWL_STYLE, (style & ~LONG_PTR(WS_POPUP)) | WS_OVERLAPPEDWINDOW);
			SetWindowPlacement(g_hwnd, &g_place);
			SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
		}
		g_full = fullscreen;
	}
	InvalidateRect(g_hwnd, nullptr, FALSE);
}

void frontend::show(const bitmap_rgb32 &pic)
{
	{
		std::lock_guard<std::mutex> lock(g_view_mx);
		g_view = pic;
	}
	InvalidateRect(g_hwnd, nullptr, FALSE);
}

void frontend::post(bitmap_rgb32 &pic, zeus2_video::tween_ticket ticket, clock::time_point when, clock::duration half)
{
	g_pres.post(pic, ticket, when, half);
}

void frontend::post_later(bitmap_rgb32 &pic, uint64_t drawn, clock::time_point when, bool timed) { g_pres.post_later(pic, drawn, when, timed); }
void frontend::settle() { g_pres.settle(); }

void frontend::last_shown(bitmap_rgb32 &pic)
{
	std::lock_guard<std::mutex> lock(g_view_mx);
	pic = g_view;
}

// the desktop's own timing, from dwmapi.dll; loaded by hand so nothing new is linked
bool frontend::refresh(clock::time_point &at, double &period)
{
	static const auto get = [] {
		HMODULE m = LoadLibraryExA("dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return m ? reinterpret_cast<HRESULT (WINAPI *)(HWND, DWM_TIMING_INFO *)>(reinterpret_cast<void *>(GetProcAddress(m, "DwmGetCompositionTimingInfo"))) : nullptr;
	}();
	DWM_TIMING_INFO t = {};
	t.cbSize = sizeof t;
	LARGE_INTEGER now, rate;
	if (!get || FAILED(get(nullptr, &t)) || !t.qpcRefreshPeriod || !QueryPerformanceCounter(&now) || !QueryPerformanceFrequency(&rate))
		return false;
	period = double(t.qpcRefreshPeriod) / double(rate.QuadPart);
	at = clock::now() - std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(double(int64_t(uint64_t(now.QuadPart) - t.qpcVBlank)) / double(rate.QuadPart)));
	return true;
}

bool frontend::pump()
{
	MSG msg;
	bool quit = false;
	while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
	{
		if (msg.message == WM_QUIT)
			quit = true;
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
	if (g_ctl->grab)
		capture(g_hwnd, false);
	else if (g_ctl->capture_wanted && GetForegroundWindow() == g_hwnd)
		capture(g_hwnd, true);
	g_ctl->capture_wanted = false;
	return !quit;
}

void frontend::clear_counts() { g_pres.shown = g_pres.tweens = g_pres.late = 0; }
void frontend::set_saver(std::function<void()>) { }
void frontend::close() { g_pres.stop(); }

int main(int argc, char **argv) { return host_main(argc, argv); }

#endif
