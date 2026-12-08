// A small live host for trying Knifty Harmonies' window outside Cubase: it opens the window, runs the
// audio thread in real time with a steady sung "ah" at 220 Hz as the voice (the sound is measured, not
// played), and passes the window's parameter edits on to the audio thread as Cubase does.
//
// usage: editor_host plugin.vst3 seconds [midi]
//   midi: also hold C E G on "the MIDI track" from 3 s to 6 s, and at 9 s move Formant and Mode as automation would
//   For a look inside the page, set WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--remote-debugging-port=NNNN first.
// Every second it prints how loud the harmonies were (the voice itself is turned off), and at the end the edits.
#define NOMINMAX
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

#include <windows.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

// What Cubase does with edits from a plugin's window: they reach the audio thread as parameter changes.
class Handler : public IComponentHandler {
public:
	std::mutex m;
	std::vector<std::pair<ParamID, ParamValue>> pending;
	std::atomic<int> edits {0};
	tresult PLUGIN_API beginEdit (ParamID) override { return kResultOk; }
	tresult PLUGIN_API performEdit (ParamID id, ParamValue v) override
	{
		std::lock_guard<std::mutex> l (m);
		pending.push_back ({id, v});
		edits++;
		fprintf (stderr, "edit %u = %.4f\n", (unsigned)id, v);
		return kResultOk;
	}
	tresult PLUGIN_API endEdit (ParamID) override { return kResultOk; }
	tresult PLUGIN_API restartComponent (int32) override { return kResultOk; }
	tresult PLUGIN_API queryInterface (const TUID iid, void** obj) override
	{
		if (FUnknownPrivate::iidEqual (iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual (iid, FUnknown::iid)) { *obj = this; return kResultOk; }
		*obj = nullptr;
		return kNoInterface;
	}
	uint32 PLUGIN_API addRef () override { return 1; }
	uint32 PLUGIN_API release () override { return 1; }
};

static IEditController* gCtrl = nullptr;

int main (int argc, char** argv)
{
	if (argc < 3) { fprintf (stderr, "usage: editor_host plugin.vst3 seconds [midi]\n"); return 1; }
	const double seconds = atof (argv[2]);
	const bool midi = argc > 3 && std::string (argv[3]) == "midi";
	CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);

	std::string err;
	auto module = VST3::Hosting::Module::create (argv[1], err);
	if (!module) { fprintf (stderr, "load failed: %s\n", err.c_str ()); return 1; }
	IPtr<IComponent> comp;
	for (auto& ci : module->getFactory ().classInfos ())
		if (ci.category () == kVstAudioEffectClass) { comp = module->getFactory ().createInstance<IComponent> (ci.ID ()); break; }
	if (!comp) { fprintf (stderr, "no effect class\n"); return 1; }
	HostApplication host;
	if (comp->initialize (&host) != kResultOk) { fprintf (stderr, "initialize failed\n"); return 1; }
	FUnknownPtr<IAudioProcessor> proc (comp);
	FUnknownPtr<IEditController> ctrl (comp);
	Handler handler;
	ctrl->setComponentHandler (&handler);
	gCtrl = ctrl;

	const double sr = 48000; const int block = 256;
	SpeakerArrangement in = SpeakerArr::kStereo, out = SpeakerArr::kStereo;
	proc->setBusArrangements (&in, 1, &out, 1);
	ProcessSetup setup {kRealtime, kSample32, block, sr};
	proc->setupProcessing (setup);
	comp->activateBus (kAudio, kInput, 0, true);
	comp->activateBus (kAudio, kOutput, 0, true);
	comp->activateBus (kEvent, kInput, 0, true);
	comp->setActive (true);
	proc->setProcessing (true);

	std::atomic<bool> stop {false};
	std::atomic<float> peak {0};
	std::thread audio ([&] {
		HostProcessData data;
		data.prepare (*comp, 0, kSample32);
		std::vector<float> L (block), R (block), V (block);
		float* outs[2] = {L.data (), R.data ()};
		float* ins[2] = {V.data (), V.data ()};
		data.setChannelBuffers (kOutput, 0, outs, 2);
		data.setChannelBuffers (kInput, 0, ins, 2);
		double ph = 0;
		float second = 0;
		EventList events; ParameterChanges changes;
		data.inputEvents = &events; data.inputParameterChanges = &changes;
		data.processMode = kRealtime; data.numSamples = block;
		auto next = std::chrono::steady_clock::now ();
		long pos = 0;
		const long every = (long)(2 * sr);
		while (!stop) {
			events.clear (); changes.clearQueue ();
			{ std::lock_guard<std::mutex> l (handler.m);
			  for (auto& [id, v] : handler.pending) { int32 qi, pi; changes.addParameterData (id, qi)->addPoint (0, v, pi); }
			  handler.pending.clear (); }
			if (midi && pos <= sr * 3 && pos + block > sr * 3)
				for (int p : {60, 64, 67}) { Event e {}; e.type = Event::kNoteOnEvent; e.noteOn.pitch = (int16)p; e.noteOn.velocity = 0.8f; e.noteOn.noteId = -1; events.addEvent (e); }
			if (midi && pos <= sr * 6 && pos + block > sr * 6)
				for (int p : {60, 64, 67}) { Event e {}; e.type = Event::kNoteOffEvent; e.noteOff.pitch = (int16)p; e.noteOff.noteId = -1; events.addEvent (e); }
			for (int i = 0; i < block; i++) { // "ah" at 220 Hz: a few harmonics, falling
				double v = 0;
				for (int k = 1; k <= 8; k++) v += std::sin (ph * k) / k;
				V[i] = (float)(0.25 * v);
				ph += 2 * 3.141592653589793 * 220 / sr;
			}
			proc->process (data);
			float pk = peak;
			for (int i = 0; i < block; i++) { const float a = std::max (std::fabs (L[i]), std::fabs (R[i])); pk = std::max (pk, a); second = std::max (second, a); }
			peak = pk;
			pos += block;
			if (pos % (long)sr < block) { fprintf (stderr, "%2lds: loudest %.3f\n", pos / (long)sr, second); second = 0; }
			next += std::chrono::microseconds ((long long)(block / sr * 1e6));
			std::this_thread::sleep_until (next);
		}
	});

	WNDCLASSW wc {};
	wc.lpfnWndProc = [] (HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY) { PostQuitMessage (0); return 0; }
		return DefWindowProcW (h, m, w, l);
	};
	wc.hInstance = GetModuleHandleW (nullptr); wc.lpszClassName = L"KniftyEditorHost"; wc.hCursor = LoadCursor (nullptr, IDC_ARROW);
	RegisterClassW (&wc);
	ctrl->setParamNormalized (1, 0); { std::lock_guard<std::mutex> l (handler.m); handler.pending.push_back ({1, 0.0}); }
	IPtr<IPlugView> view = owned (ctrl->createView (ViewType::kEditor));
	if (!view) { fprintf (stderr, "no window\n"); stop = true; audio.join (); return 1; }
	ViewRect vr; view->getSize (&vr);
	RECT r {0, 0, vr.getWidth (), vr.getHeight ()};
	AdjustWindowRect (&r, WS_OVERLAPPEDWINDOW, FALSE);
	HWND win = CreateWindowW (L"KniftyEditorHost", L"Knifty Harmonies (editor_host)", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
	if (view->attached (win, kPlatformTypeHWND) != kResultOk) fprintf (stderr, "attach refused\n");
	SetTimer (win, 1, (UINT)(seconds * 1000), [] (HWND h, UINT, UINT_PTR, DWORD) { DestroyWindow (h); });
	// as automation would, after 9 s: Formant to +6, Mode to Both
	if (midi) SetTimer (win, 2, 9000, [] (HWND h, UINT, UINT_PTR id, DWORD) {
		KillTimer (h, id);
		gCtrl->setParamNormalized (2, 0.75); gCtrl->setParamNormalized (9, 1.0);
	});
	MSG msg;
	while (GetMessageW (&msg, nullptr, 0, 0) > 0) { TranslateMessage (&msg); DispatchMessageW (&msg); }

	view->removed ();
	view = nullptr;
	stop = true;
	audio.join ();
	proc->setProcessing (false);
	comp->setActive (false);
	comp->terminate ();
	fprintf (stderr, "edits %d, loudest sample %.3f\n", handler.edits.load (), peak.load ());
	return 0;
}
