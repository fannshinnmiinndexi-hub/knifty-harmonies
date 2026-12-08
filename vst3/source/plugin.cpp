// Knifty Harmonies as a VST3 insert effect.
// Put it on a vocal track, send a MIDI track to it, and the held notes sing
// the voice back. Parameters and defaults are the page's "First take".
// vstsinglecomponenteffect.h must come before any other SDK header
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "base/source/fstreamer.h"
#include "base/source/fobject.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include <windows.h>

#include "harmonizer.h"
#include "page_out.h"
#include "webpanel.h"
#include "json.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace knifty {

enum ParamId { kHarm, kDry, kFormant, kWidth, kDetune, kReverb, kRough, kScatter, kWobble,
               kMode, kStack, kTrack, kFreeze, kBypass, kNumParams };

struct RangeDef { ParamId id; const TChar* name; const TChar* units; double lo, hi, def; int precision; };
static const RangeDef kRanges[] = {
	{kHarm,    STR16 ("Harmonies"),      nullptr,          0, 1.5, 0.9,  2},
	{kDry,     STR16 ("Your own voice"), nullptr,          0, 1.5, 0.6,  2},
	{kFormant, STR16 ("Formant"),        STR16 ("st"),   -12, 12,  0,    1},
	{kWidth,   STR16 ("Width"),          nullptr,          0, 1,   0.6,  2},
	{kDetune,  STR16 ("Detune"),         STR16 ("cents"),  0, 25,  7,    1},
	{kReverb,  STR16 ("Reverb"),         nullptr,          0, 1,   0.25, 2},
	{kRough,   STR16 ("Rough"),          nullptr,          0, 1,   0,    2},
	{kScatter, STR16 ("Scatter"),        nullptr,          0, 1,   0,    2},
	{kWobble,  STR16 ("Wobble"),         nullptr,          0, 1,   0,    2},
	{kTrack,   STR16 ("Mouth follows"),  nullptr,          0, 1,   0,    2},
};

// The copies of every held note, in semitones. These are the stacks the
// page's presets use.
struct StackDef { const TChar* name; std::vector<double> offsets; };
static const StackDef kStacks[] = {
	{STR16 ("Unison"),               {0}},
	{STR16 ("Plus octave up"),       {0, 12}},
	{STR16 ("Octave below and above"), {-12, 0, 12}},
	{STR16 ("Only octaves apart"),   {-12, 12}},
	{STR16 ("Octave and twelfth up"), {0, 12, 19}},
	{STR16 ("One and two octaves down"), {-24, -12}},
};
static constexpr int kNumStacks = sizeof (kStacks) / sizeof (kStacks[0]);
static const TChar* kModes[] = {STR16 ("Harmonies"), STR16 ("Vocoder"), STR16 ("Both")};

static const FUID kClassId (0x6B6E6966, 0x74794861, 0x726D6F6E, 0x69657331);
static constexpr int32 kStateVersion = 1;
static constexpr int kChunk = 128;

// The plugin's Contents/Resources folder.
static std::filesystem::path resources ()
{
	HMODULE mod = nullptr;
	wchar_t buf[2048];
	if (!GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&resources, &mod)) return {};
	const DWORD n = GetModuleFileNameW (mod, buf, 2048);
	if (!n || n >= 2048) return {};
	return std::filesystem::path (buf).parent_path ().parent_path () / "Resources";
}
static bool readFile (const std::filesystem::path& f, std::string& out)
{
	std::ifstream in (f, std::ios::binary);
	if (!in) return false;
	out.assign (std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char> ());
	return true;
}

class Editor; // the page's block size; the engine looks for pulses once per block, so it always gets 128

class Plugin : public SingleComponentEffect {
public:
	static FUnknown* createInstance (void*) { return (IAudioProcessor*)new Plugin; }

	tresult PLUGIN_API initialize (FUnknown* context) SMTG_OVERRIDE
	{
		tresult r = SingleComponentEffect::initialize (context);
		if (r != kResultOk) return r;
		addAudioInput (STR16 ("Voice"), SpeakerArr::kStereo);
		addAudioOutput (STR16 ("Out"), SpeakerArr::kStereo);
		addEventInput (STR16 ("Notes"), 16);

		for (const auto& d : kRanges) {
			auto* p = new RangeParameter (d.name, d.id, d.units, d.lo, d.hi, d.def);
			p->setPrecision (d.precision);
			parameters.addParameter (p);
		}
		auto* mode = new StringListParameter (STR16 ("Mode"), kMode);
		for (auto* m : kModes) mode->appendString (m);
		parameters.addParameter (mode);
		auto* stack = new StringListParameter (STR16 ("Voices"), kStack);
		for (const auto& s : kStacks) stack->appendString (s.name);
		parameters.addParameter (stack);
		parameters.addParameter (STR16 ("Freeze"), nullptr, 1, 0, ParameterInfo::kCanAutomate, kFreeze);
		parameters.addParameter (STR16 ("Bypass"), nullptr, 1, 0,
		                         ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass, kBypass);

		for (int i = 0; i < kNumParams; i++)
			norm[i] = parameters.getParameter (i)->getInfo ().defaultNormalizedValue;
		return kResultOk;
	}

	tresult PLUGIN_API setActive (TBool state) SMTG_OVERRIDE
	{
		if (state) {
			const double sr = processSetup.sampleRate > 0 ? processSetup.sampleRate : 48000;
			h = std::make_unique<Harmonizer> (sr);
			h->stack.reserve (8);
			reverb = std::make_unique<PageReverb> (sr);
			comp = std::make_unique<Compressor> ((float)sr);
			for (bool& b : held) b = false;
			for (bool& b : winHeld) b = false;
			midiMask[0] = 0; midiMask[1] = 0;
			rate = sr;
			fill = 0;
			for (int i = 0; i < kChunk; i++) fifoL[i] = fifoR[i] = qOutL[i] = qOutR[i] = 0.f;
			stackIndex = -1;
		} else {
			h.reset (); reverb.reset (); comp.reset ();
		}
		return SingleComponentEffect::setActive (state);
	}

	// Everything comes out late by one 128-frame block plus the compressor's 6 ms look-ahead;
	// Cubase makes up for it.
	uint32 PLUGIN_API getLatencySamples () SMTG_OVERRIDE
	{
		const double sr = processSetup.sampleRate > 0 ? processSetup.sampleRate : 48000;
		return kChunk + std::min ((uint32)(0.006f * (float)sr), (uint32)1023);
	}
	// the reverb rings 2.4 s after the voice stops
	uint32 PLUGIN_API getTailSamples () SMTG_OVERRIDE
	{
		const double sr = processSetup.sampleRate > 0 ? processSetup.sampleRate : 48000;
		return (uint32)(2.4 * sr) + getLatencySamples ();
	}

	tresult PLUGIN_API canProcessSampleSize (int32 size) SMTG_OVERRIDE
	{
		return size == kSample32 ? kResultTrue : kResultFalse;
	}

	// Mono or stereo in, mono or stereo out.
	tresult PLUGIN_API setBusArrangements (SpeakerArrangement* inputs, int32 numIns,
	                                       SpeakerArrangement* outputs, int32 numOuts) SMTG_OVERRIDE
	{
		if (numIns != 1 || numOuts != 1) return kResultFalse;
		const int ci = SpeakerArr::getChannelCount (inputs[0]), co = SpeakerArr::getChannelCount (outputs[0]);
		if (ci < 1 || ci > 2 || co < 1 || co > 2) return kResultFalse;
		if (auto* b = FCast<AudioBus> (audioInputs.at (0))) b->setArrangement (inputs[0]);
		if (auto* b = FCast<AudioBus> (audioOutputs.at (0))) b->setArrangement (outputs[0]);
		return kResultTrue;
	}

	tresult PLUGIN_API process (ProcessData& data) SMTG_OVERRIDE
	{
		if (IParameterChanges* pc = data.inputParameterChanges) {
			for (int32 i = 0; i < pc->getParameterCount (); i++) {
				IParamValueQueue* q = pc->getParameterData (i);
				const int32 n = q ? q->getPointCount () : 0;
				int32 offset; ParamValue v;
				if (n > 0 && q->getPoint (n - 1, offset, v) == kResultOk && q->getParameterId () < kNumParams)
					norm[q->getParameterId ()] = v;
			}
		}
		if (!h) { Cmd c; while (cmds.pop (c)) {} return kResultOk; }
		applyParams ();
		runCommands ();

		IEventList* events = data.inputEvents;
		const int32 numEvents = events ? events->getEventCount () : 0;
		int32 ei = 0;
		const int32 n = data.numSamples;
		if (n <= 0 || data.numOutputs < 1 || !data.outputs[0].channelBuffers32) {
			for (; ei < numEvents; ei++) { Event e; if (events->getEvent (ei, e) == kResultOk) handle (e); }
			return kResultOk;
		}

		const AudioBusBuffers* in = data.numInputs > 0 ? &data.inputs[0] : nullptr;
		const int nin = in && in->channelBuffers32 ? in->numChannels : 0;
		float* in0 = nin > 0 ? in->channelBuffers32[0] : nullptr;
		float* in1 = nin > 1 ? in->channelBuffers32[1] : in0;
		AudioBusBuffers& out = data.outputs[0];
		float* out0 = out.channelBuffers32[0];
		float* out1 = out.numChannels > 1 ? out.channelBuffers32[1] : nullptr;
		out.silenceFlags = 0;

		// Like the page, the engine works in fixed blocks of 128 frames, whatever block Cubase sends;
		// notes take effect at the start of the block they fall in. That costs 128 frames of latency.
		for (int32 i = 0; i < n; i++) {
			const float ol = qOutL[fill], orr = qOutR[fill];
			fifoL[fill] = in0 ? in0[i] : 0.f; fifoR[fill] = in1 ? in1[i] : 0.f;
			if (++fill == kChunk) {
				for (; ei < numEvents; ei++) {
					Event e;
					if (events->getEvent (ei, e) != kResultOk) continue;
					if (e.sampleOffset > i) break;
					handle (e);
				}
				renderQuantum ();
				fill = 0;
			}
			if (out1) { out0[i] = ol; out1[i] = orr; }
			else out0[i] = 0.5f * (ol + orr);
		}
		for (; ei < numEvents; ei++) { Event e; if (events->getEvent (ei, e) == kResultOk) handle (e); }
		return kResultOk;
	}

	// ---------- the window (its thread) ----------

	IPlugView* PLUGIN_API createView (FIDString name) SMTG_OVERRIDE;
	void editorGone (Editor* e) { if (editor == e) { editor = nullptr; sendNote (Cmd::kClear, 0); } }

	// A parameter changed from outside the window (automation, a preset, the project): the window follows.
	tresult PLUGIN_API setParamNormalized (ParamID id, ParamValue v) SMTG_OVERRIDE
	{
		const tresult r = SingleComponentEffect::setParamNormalized (id, v);
		if (!fromEditor && id < kNumParams) tellWindow (id, v);
		return r;
	}
	void tellWindow (ParamID id, ParamValue v);

	// A message from the page (see ui/host.js).
	void fromPage (const std::string& text, web::Panel& panel)
	{
		json::Value m;
		if (!json::Parser (text).parse (m)) return;
		const std::string t = m["t"].str;
		if (t == "hello") { panel.post (stateJson ()); lastLive.clear (); }
		else if (t == "edit") {
			const int id = (int)m["id"].number (-1);
			const double v = std::min (1.0, std::max (0.0, m["v"].number ()));
			if (id < 0 || id >= kNumParams) return;
			fromEditor = true;
			beginEdit (id); SingleComponentEffect::setParamNormalized (id, v); performEdit (id, v); endEdit (id);
			fromEditor = false;
		} else if (t == "on" || t == "off") {
			const int n = (int)m["n"].number (-1);
			if (n >= 0 && n < 128) sendNote (t == "on" ? Cmd::kOn : Cmd::kOff, n);
		} else if (t == "clear") sendNote (Cmd::kClear, 0);
	}
	std::string stateJson ()
	{
		std::string out = "{\"t\":\"state\",\"norm\":[";
		char b[64];
		for (int id = 0; id < kNumParams; id++) { std::snprintf (b, sizeof b, "%s%.17g", id ? "," : "", getParamNormalized (id)); out += b; }
		return out + "]}";
	}
	// The voice's pitch and the notes the track holds, when they change.
	std::string liveJson ()
	{
		char b[48];
		std::snprintf (b, sizeof b, "{\"t\":\"live\",\"hz\":%.0f,\"midi\":[", (double)sungHz.load ());
		std::string out = b;
		bool first = true;
		for (int k = 0; k < 128; k++)
			if (midiMask[k >> 6].load () >> (k & 63) & 1) { std::snprintf (b, sizeof b, "%s%d", first ? "" : ",", k); out += b; first = false; }
		out += "]}";
		if (out == lastLive) return {};
		lastLive = out;
		return out;
	}
	// The page: index.html as it is, with ui/host.js loaded before its scripts.
	bool serve (const std::string& path, std::string& body, std::string& type)
	{
		if (path.find ("..") != std::string::npos || path.find (':') != std::string::npos) return false;
		const std::string name = path.empty () ? "index.html" : path;
		if (!readFile (resources () / "ui" / std::filesystem::u8path (name), body)) return false;
		if (name == "index.html") {
			const size_t at = body.find ("<script>");
			if (at != std::string::npos) body.insert (at, "<script src=\"host.js\"></script>\n");
		}
		type = web::typeOf (name);
		return true;
	}

	tresult PLUGIN_API getState (IBStream* state) SMTG_OVERRIDE
	{
		IBStreamer s (state, kLittleEndian);
		s.writeInt32 (kStateVersion);
		s.writeInt32 (kNumParams);
		for (int i = 0; i < kNumParams; i++) s.writeDouble (norm[i]);
		return kResultOk;
	}

	tresult PLUGIN_API setState (IBStream* state) SMTG_OVERRIDE
	{
		IBStreamer s (state, kLittleEndian);
		int32 version = 0, count = 0;
		if (!s.readInt32 (version) || !s.readInt32 (count) || version != kStateVersion) return kResultFalse;
		for (int i = 0; i < count; i++) {
			double v;
			if (!s.readDouble (v)) return kResultFalse;
			if (i < kNumParams) {
				norm[i] = v;
				SingleComponentEffect::setParamNormalized (i, v);
			}
		}
		if (componentHandler) componentHandler->restartComponent (kParamValuesChanged);
		return kResultOk;
	}

private:
	// what the window asks of the audio thread
	struct Cmd { enum { kOn, kOff, kClear }; int op = 0, note = 0; };
	struct CmdRing {
		static constexpr int N = 512;
		Cmd buf[N];
		std::atomic<int> w {0}, r {0};
		bool push (const Cmd& c) { const int i = w.load (std::memory_order_relaxed), nx = (i + 1) % N; if (nx == r.load (std::memory_order_acquire)) return false; buf[i] = c; w.store (nx, std::memory_order_release); return true; }
		bool pop (Cmd& c) { const int i = r.load (std::memory_order_relaxed); if (i == w.load (std::memory_order_acquire)) return false; c = buf[i]; r.store ((i + 1) % N, std::memory_order_release); return true; }
	} cmds;
	void sendNote (int op, int note) { Cmd c; c.op = op; c.note = note; cmds.push (c); }
	void runCommands ()
	{
		Cmd c;
		while (cmds.pop (c)) {
			if (c.op == Cmd::kClear) { for (int k = 0; k < 128; k++) if (winHeld[k]) { winHeld[k] = false; if (!held[k]) h->noteOff (k); } }
			else if (c.op == Cmd::kOn) { if (!winHeld[c.note]) { winHeld[c.note] = true; if (!held[c.note]) h->noteOn (c.note); } }
			else if (winHeld[c.note]) { winHeld[c.note] = false; if (!held[c.note]) h->noteOff (c.note); }
		}
	}
	bool winHeld[128] {};                 // keys held in the window
	std::atomic<uint64_t> midiMask[2] {}; // the track's held notes, for the window
	std::atomic<float> sungHz {0};
	double rate = 48000;
	Editor* editor = nullptr;
	bool fromEditor = false;
	std::string lastLive;
	void showMidi ()
	{
		uint64_t m[2] = {};
		for (int k = 0; k < 128; k++) if (held[k]) m[k >> 6] |= 1ull << (k & 63);
		midiMask[0] = m[0]; midiMask[1] = m[1];
	}

	std::atomic<double> norm[kNumParams];
	std::unique_ptr<Harmonizer> h;
	std::unique_ptr<PageReverb> reverb;
	std::unique_ptr<Compressor> comp;
	bool held[128] {};
	int stackIndex = -1;
	bool bypass = false;
	double harm = 0.9, dry = 0.6, rev = 0.25;
	float mono[kChunk], wetL[kChunk], wetR[kChunk];
	float fifoL[kChunk] {}, fifoR[kChunk] {}, qOutL[kChunk] {}, qOutR[kChunk] {};
	int fill = 0;

	double plain (int id) const
	{
		for (const auto& d : kRanges) if (d.id == id) return d.lo + norm[id] * (d.hi - d.lo);
		return norm[id];
	}
	static int listIndex (double v, int count) { return std::min (count - 1, (int)(v * count)); }

	void applyParams ()
	{
		harm = plain (kHarm); dry = plain (kDry); rev = plain (kReverb);
		h->formant = std::pow (2, plain (kFormant) / 12);
		h->width = plain (kWidth); h->detune = plain (kDetune);
		h->rough = plain (kRough); h->scatter = plain (kScatter); h->wobble = plain (kWobble);
		h->track = plain (kTrack);
		h->mode = listIndex (norm[kMode], 3);
		h->freeze = norm[kFreeze] >= 0.5;
		bypass = norm[kBypass] >= 0.5;
		const int si = listIndex (norm[kStack], kNumStacks);
		if (si != stackIndex) {
			// as the page does on a new preset: let go, then sing the held notes with the new stack
			stackIndex = si;
			h->allOff ();
			h->stack = kStacks[si].offsets;
			for (int k = 0; k < 128; k++) if (held[k] || winHeld[k]) h->noteOn (k);
		}
	}

	void handle (const Event& e)
	{
		if (e.type == Event::kNoteOnEvent) {
			const int p = e.noteOn.pitch;
			if (p < 0 || p > 127) return;
			if (e.noteOn.velocity <= 0) { noteOff (p); return; }
			if (held[p]) return;
			held[p] = true; showMidi ();
			if (!winHeld[p]) h->noteOn (p);
		} else if (e.type == Event::kNoteOffEvent) {
			noteOff (e.noteOff.pitch);
		}
	}
	void noteOff (int p)
	{
		if (p < 0 || p > 127) return;
		if (!held[p]) return;
		held[p] = false; showMidi ();
		if (!winHeld[p]) h->noteOff (p);
	}

	// One 128-frame block, as the page wires it, in float like Web Audio: harmonies, their
	// reverb and your own voice are summed into the compressor.
	void renderQuantum ()
	{
		for (int i = 0; i < kChunk; i++) mono[i] = 0.5f * (fifoL[i] + fifoR[i]);
		h->process (mono, wetL, wetR, kChunk);
		sungHz.store (h->voiced ? (float)(rate / h->period) : 0.f, std::memory_order_relaxed);
		const float fh = (float)harm, fd = (float)dry, fr = (float)rev;
		for (int i = 0; i < kChunk; i++) {
			const float dl = fifoL[i], dr = fifoR[i];
			float l, r;
			if (bypass) { l = dl; r = dr; comp->delayOnly (l, r); }
			else {
				const float hl = wetL[i] * fh, hr = wetR[i] * fh;
				float rl, rr;
				reverb->process (hl, hr, rl, rr);
				l = hl + rl * fr + dl * fd; r = hr + rr * fr + dr * fd;
				comp->process (l, r);
			}
			qOutL[i] = l; qOutR[i] = r;
		}
	}
};

// The plugin's window: the page, in WebView2 (see webpanel.h and ui/host.js).
class Editor : public FObject, public IPlugView, public IPlugViewContentScaleSupport {
public:
	explicit Editor (Plugin* p) : plugin (p) { plugin->addRef (); }
	~Editor () override { panel.close (); plugin->editorGone (this); plugin->release (); }

	tresult PLUGIN_API isPlatformTypeSupported (FIDString type) SMTG_OVERRIDE { return std::strcmp (type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse; }
	tresult PLUGIN_API attached (void* parent, FIDString type) SMTG_OVERRIDE
	{
		if (std::strcmp (type, kPlatformTypeHWND) != 0) return kResultFalse;
		panel.serve = [this] (const std::string& path, std::string& body, std::string& t) { return plugin->serve (path, body, t); };
		panel.onMessage = [this] (const std::string& m) { plugin->fromPage (m, panel); };
		panel.onTimer = [this] { const std::string t = plugin->liveJson (); if (!t.empty ()) panel.post (t); };
		panel.onError = [this] (const std::string& why) { showError (why); };
		panel.open ((HWND)parent, rect.getWidth (), rect.getHeight (), "harmonies.knifty", "index.html");
		return kResultOk;
	}
	tresult PLUGIN_API removed () SMTG_OVERRIDE { if (note) { DestroyWindow (note); note = nullptr; } panel.close (); return kResultOk; }
	tresult PLUGIN_API onWheel (float) SMTG_OVERRIDE { return kResultFalse; }
	tresult PLUGIN_API onKeyDown (char16, int16, int16) SMTG_OVERRIDE { return kResultFalse; }
	tresult PLUGIN_API onKeyUp (char16, int16, int16) SMTG_OVERRIDE { return kResultFalse; }
	tresult PLUGIN_API getSize (ViewRect* r) SMTG_OVERRIDE { if (!r) return kInvalidArgument; *r = rect; return kResultOk; }
	tresult PLUGIN_API onSize (ViewRect* r) SMTG_OVERRIDE
	{
		if (!r) return kInvalidArgument;
		rect = *r;
		panel.resize (rect.getWidth (), rect.getHeight ());
		return kResultOk;
	}
	tresult PLUGIN_API onFocus (TBool) SMTG_OVERRIDE { return kResultOk; }
	tresult PLUGIN_API setContentScaleFactor (ScaleFactor) SMTG_OVERRIDE { panel.fit (); return kResultOk; }
	tresult PLUGIN_API setFrame (IPlugFrame* f) SMTG_OVERRIDE { frame = f; return kResultOk; }
	tresult PLUGIN_API canResize () SMTG_OVERRIDE { return kResultTrue; }
	tresult PLUGIN_API checkSizeConstraint (ViewRect* r) SMTG_OVERRIDE
	{
		if (!r) return kInvalidArgument;
		if (r->getWidth () < kMinW) r->right = r->left + kMinW;
		if (r->getHeight () < kMinH) r->bottom = r->top + kMinH;
		return kResultOk;
	}

	web::Panel panel;

	OBJ_METHODS (Editor, FObject)
	DEFINE_INTERFACES
		DEF_INTERFACE (IPlugView)
		DEF_INTERFACE (IPlugViewContentScaleSupport)
	END_DEFINE_INTERFACES (FObject)
	REFCOUNT_METHODS (FObject)

private:
	static constexpr int kMinW = 640, kMinH = 480;
	Plugin* plugin;
	IPlugFrame* frame = nullptr;
	ViewRect rect {0, 0, 900, 740};
	HWND note = nullptr;

	void showError (const std::string& why)
	{
		if (!panel.hwnd || note) return;
		const std::wstring text = web::widen ("Knifty Harmonies could not show its window: " + why + ". The sound and the parameters work as before.");
		note = CreateWindowExW (0, L"STATIC", text.c_str (), WS_CHILD | WS_VISIBLE | SS_CENTER, 20, 40, rect.getWidth () - 40, 80, panel.hwnd, nullptr, nullptr, nullptr);
	}
};

IPlugView* PLUGIN_API Plugin::createView (FIDString name)
{
	if (!name || std::strcmp (name, ViewType::kEditor) != 0) return nullptr;
	if (editor) return nullptr; // one window at a time
	editor = new Editor (this);
	return editor;
}

void Plugin::tellWindow (ParamID id, ParamValue v)
{
	if (!editor) return;
	char b[96];
	std::snprintf (b, sizeof b, "{\"t\":\"param\",\"id\":%u,\"v\":%.17g}", (unsigned)id, v);
	editor->panel.post (b);
}

} // namespace knifty

BEGIN_FACTORY_DEF ("Knifty", "", "")
	DEF_CLASS2 (INLINE_UID_FROM_FUID (knifty::kClassId), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "Knifty Harmonies", 0, "Fx|Pitch Shift", "1.2.0", kVstVersionString,
	            knifty::Plugin::createInstance)
END_FACTORY
