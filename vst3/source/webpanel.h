// A web page in a child window, through Microsoft's WebView2 (Windows 10 and 11 have its runtime).
// WebView2Loader.dll is loaded from the folder of the module this code is in (the plugin's DLL or a test program).
// Every request to https://<host>/ is answered by serve(), so the page's files can live anywhere.
// Must be used on one thread with COM initialized as STA (a host's window thread is).
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include "WebView2.h"

namespace web {

inline std::wstring widen (const std::string& s)
{
	if (s.empty ()) return {};
	const int n = MultiByteToWideChar (CP_UTF8, 0, s.data (), (int)s.size (), nullptr, 0);
	std::wstring w (n, L'\0');
	MultiByteToWideChar (CP_UTF8, 0, s.data (), (int)s.size (), w.data (), n);
	return w;
}
inline std::string narrow (const wchar_t* w)
{
	if (!w || !*w) return {};
	const int n = WideCharToMultiByte (CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
	std::string s (n > 0 ? n - 1 : 0, '\0');
	if (n > 1) WideCharToMultiByte (CP_UTF8, 0, w, -1, s.data (), n, nullptr, nullptr);
	return s;
}

// A COM callback object around a std::function. Starts with one reference, which the maker releases.
template <class I, const IID& Iid, class... A>
class Handler final : public I {
public:
	explicit Handler (std::function<HRESULT (A...)> f) : fn (std::move (f)) {}
	HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** out) override
	{
		if (IsEqualIID (riid, IID_IUnknown) || IsEqualIID (riid, Iid)) { *out = static_cast<I*> (this); AddRef (); return S_OK; }
		*out = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef () override { return (ULONG)InterlockedIncrement (&refs); }
	ULONG STDMETHODCALLTYPE Release () override { const LONG r = InterlockedDecrement (&refs); if (!r) delete this; return (ULONG)r; }
	HRESULT STDMETHODCALLTYPE Invoke (A... a) override { return fn ? fn (a...) : S_OK; }
private:
	std::function<HRESULT (A...)> fn;
	LONG refs = 1;
};

using EnvDone = Handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>;
using CtlDone = Handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>;
using OnMsg = Handler<ICoreWebView2WebMessageReceivedEventHandler, IID_ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>;
using OnReq = Handler<ICoreWebView2WebResourceRequestedEventHandler, IID_ICoreWebView2WebResourceRequestedEventHandler, ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs*>;
using OnNewWin = Handler<ICoreWebView2NewWindowRequestedEventHandler, IID_ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*>;

class Panel {
public:
	// path is what follows https://<host>/ (no query); return false for 404
	std::function<bool (const std::string& path, std::string& body, std::string& type)> serve;
	std::function<void (const std::string& json)> onMessage;
	std::function<void ()> onTimer;     // every 30 ms while open
	std::function<void (const std::string& why)> onError;
	HWND hwnd = nullptr;

	~Panel () { close (); }

	bool open (HWND parent, int w, int h, const std::string& host, const std::string& firstPage, unsigned background = 0x13100d)
	{
		static bool registered = false;
		if (!registered) {
			WNDCLASSW wc {};
			wc.lpfnWndProc = proc; wc.hInstance = module (); wc.lpszClassName = L"KniftyWebPanel";
			wc.hCursor = LoadCursor (nullptr, IDC_ARROW);
			wc.hbrBackground = CreateSolidBrush (RGB ((background >> 16) & 255, (background >> 8) & 255, background & 255));
			RegisterClassW (&wc);
			registered = true;
		}
		hwnd = CreateWindowExW (0, L"KniftyWebPanel", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, w, h, parent, nullptr, module (), nullptr);
		if (!hwnd) return fail ("the window could not be made");
		SetWindowLongPtrW (hwnd, GWLP_USERDATA, (LONG_PTR)this);
		SetTimer (hwnd, 1, 30, nullptr);
		fit ();
		prefix = "https://" + host + "/";
		bg = background;

		using Create = HRESULT (STDAPICALLTYPE*) (PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
		static HMODULE loader = nullptr;
		if (!loader) loader = LoadLibraryW ((folder () + L"\\WebView2Loader.dll").c_str ());
		auto create = loader ? (Create)(void*)GetProcAddress (loader, "CreateCoreWebView2EnvironmentWithOptions") : nullptr;
		if (!create) return fail ("WebView2Loader.dll was not found beside the plugin");

		wchar_t local[MAX_PATH] = L"";
		GetEnvironmentVariableW (L"LOCALAPPDATA", local, MAX_PATH);
		const std::wstring data = std::wstring (local) + L"\\Knifty\\WebView2";
		const std::wstring url = widen (prefix + firstPage);
		alive = std::make_shared<bool> (true);
		auto still = alive;
		auto* envDone = new EnvDone ([this, still, url] (HRESULT hr, ICoreWebView2Environment* e) -> HRESULT {
			if (!*still) return S_OK;
			if (FAILED (hr) || !e) { fail ("the WebView2 runtime did not start"); return S_OK; }
			env = e; env->AddRef ();
			auto* ctlDone = new CtlDone ([this, still, url] (HRESULT hr2, ICoreWebView2Controller* c) -> HRESULT {
				if (!*still) return S_OK;
				if (FAILED (hr2) || !c) { fail ("the page could not be made"); return S_OK; }
				ready (c, url);
				return S_OK;
			});
			env->CreateCoreWebView2Controller (hwnd, ctlDone);
			ctlDone->Release ();
			return S_OK;
		});
		const HRESULT hr = create (nullptr, data.c_str (), nullptr, envDone);
		envDone->Release ();
		if (FAILED (hr)) return fail ("the WebView2 runtime is not installed");
		return true;
	}

	void resize (int, int) { fit (); }

	// Fill the parent window, whatever size the host says: a host may scale sizes for the screen's DPI.
	void fit ()
	{
		if (!hwnd) return;
		RECT p, c;
		if (!GetClientRect (GetParent (hwnd), &p) || p.right <= 0 || p.bottom <= 0) return;
		GetClientRect (hwnd, &c);
		if (c.right != p.right || c.bottom != p.bottom) SetWindowPos (hwnd, nullptr, 0, 0, p.right, p.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
		if (ctl) ctl->put_Bounds (p);
	}

	void post (const std::string& json)
	{
		if (view) view->PostWebMessageAsJson (widen (json).c_str ());
	}

	void close ()
	{
		if (alive) *alive = false;
		if (ctl) { ctl->Close (); ctl->Release (); ctl = nullptr; }
		if (view) { view->Release (); view = nullptr; }
		if (env) { env->Release (); env = nullptr; }
		if (hwnd) { KillTimer (hwnd, 1); SetWindowLongPtrW (hwnd, GWLP_USERDATA, 0); DestroyWindow (hwnd); hwnd = nullptr; }
	}

private:
	ICoreWebView2Environment* env = nullptr;
	ICoreWebView2Controller* ctl = nullptr;
	ICoreWebView2* view = nullptr;
	std::string prefix;
	unsigned bg = 0;
	std::shared_ptr<bool> alive;

	static HINSTANCE module ()
	{
		HMODULE m = nullptr;
		GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&Panel::module, &m);
		return m;
	}
	static std::wstring folder ()
	{
		wchar_t buf[2048];
		const DWORD n = GetModuleFileNameW (module (), buf, 2048);
		std::wstring p (buf, n);
		return p.substr (0, p.find_last_of (L"\\/"));
	}
	bool fail (const std::string& why) { if (onError) onError (why); return false; }

	static LRESULT CALLBACK proc (HWND h, UINT msg, WPARAM wp, LPARAM lp)
	{
		auto* self = (Panel*)GetWindowLongPtrW (h, GWLP_USERDATA);
		if (self && msg == WM_TIMER) { self->fit (); if (self->onTimer) self->onTimer (); return 0; }
		if (self && msg == WM_SIZE && self->ctl) { RECT r {0, 0, LOWORD (lp), HIWORD (lp)}; self->ctl->put_Bounds (r); return 0; }
		return DefWindowProcW (h, msg, wp, lp);
	}

	void ready (ICoreWebView2Controller* c, const std::wstring& url)
	{
		ctl = c; ctl->AddRef ();
		ctl->get_CoreWebView2 (&view);
		fit ();
		ICoreWebView2Controller2* c2 = nullptr;
		if (SUCCEEDED (ctl->QueryInterface (IID_ICoreWebView2Controller2, (void**)&c2)) && c2) {
			COREWEBVIEW2_COLOR col {255, (BYTE)((bg >> 16) & 255), (BYTE)((bg >> 8) & 255), (BYTE)(bg & 255)};
			c2->put_DefaultBackgroundColor (col);
			c2->Release ();
		}
		ICoreWebView2Settings* st = nullptr;
		if (SUCCEEDED (view->get_Settings (&st)) && st) {
			st->put_IsStatusBarEnabled (FALSE);
			st->put_AreDefaultContextMenusEnabled (FALSE);
			st->put_IsZoomControlEnabled (FALSE);
#ifdef NDEBUG
			st->put_AreDevToolsEnabled (FALSE);
#endif
			st->Release ();
		}
		EventRegistrationToken tok;
		auto* req = new OnReq ([this] (ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT { answer (a); return S_OK; });
		view->AddWebResourceRequestedFilter (widen (prefix + "*").c_str (), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
		view->add_WebResourceRequested (req, &tok); req->Release ();
		auto* msg = new OnMsg ([this] (ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
			LPWSTR s = nullptr;
			if (SUCCEEDED (a->TryGetWebMessageAsString (&s)) && s) { const std::string m = narrow (s); CoTaskMemFree (s); if (onMessage) onMessage (m); }
			return S_OK;
		});
		view->add_WebMessageReceived (msg, &tok); msg->Release ();
		// links that open a new window go to the system's browser
		auto* nw = new OnNewWin ([] (ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
			LPWSTR u = nullptr;
			a->put_Handled (TRUE);
			if (SUCCEEDED (a->get_Uri (&u)) && u) {
				if (!wcsncmp (u, L"https://", 8) || !wcsncmp (u, L"http://", 7)) ShellExecuteW (nullptr, L"open", u, nullptr, nullptr, SW_SHOWNORMAL);
				CoTaskMemFree (u);
			}
			return S_OK;
		});
		view->add_NewWindowRequested (nw, &tok); nw->Release ();
		view->Navigate (url.c_str ());
	}

	void answer (ICoreWebView2WebResourceRequestedEventArgs* a)
	{
		ICoreWebView2WebResourceRequest* rq = nullptr;
		if (FAILED (a->get_Request (&rq)) || !rq) return;
		LPWSTR u = nullptr;
		rq->get_Uri (&u);
		std::string uri = narrow (u);
		CoTaskMemFree (u); rq->Release ();
		if (uri.compare (0, prefix.size (), prefix) != 0) return;
		std::string path = uri.substr (prefix.size ());
		path = path.substr (0, path.find_first_of ("?#"));
		std::string body, type;
		const bool ok = serve && serve (path, body, type);
		IStream* stream = ok ? SHCreateMemStream ((const BYTE*)body.data (), (UINT)body.size ()) : nullptr;
		const std::wstring headers = widen ("Content-Type: " + (ok ? type : std::string ("text/plain")) + "\r\nCache-Control: no-store");
		ICoreWebView2WebResourceResponse* resp = nullptr;
		if (SUCCEEDED (env->CreateWebResourceResponse (stream, ok ? 200 : 404, ok ? L"OK" : L"Not Found", headers.c_str (), &resp)) && resp) {
			a->put_Response (resp);
			resp->Release ();
		}
		if (stream) stream->Release ();
	}
};

// Content type by file name.
inline std::string typeOf (const std::string& path)
{
	auto ends = [&] (const char* e) { const size_t n = strlen (e); return path.size () >= n && path.compare (path.size () - n, n, e) == 0; };
	if (ends (".html")) return "text/html; charset=utf-8";
	if (ends (".css")) return "text/css; charset=utf-8";
	if (ends (".js") || ends (".mjs")) return "text/javascript; charset=utf-8";
	if (ends (".json")) return "application/json";
	if (ends (".png")) return "image/png";
	if (ends (".svg")) return "image/svg+xml";
	return "application/octet-stream";
}

} // namespace web
