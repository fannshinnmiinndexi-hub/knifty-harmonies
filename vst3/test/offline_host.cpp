// A tiny host that loads the built plugin and runs a recording through it,
// the way Cubase would: audio in blocks, notes as MIDI events, parameters as
// parameter changes. Output is raw stereo float, for comparing or listening.
//
// usage: offline_host plugin.vst3 in.f32 out.f32 notes params releaseSec [inChannels blockSize]
//   notes:  comma list of MIDI notes, all pressed at the start; or pitch@on:off in seconds
//           (off 0 = held to the end), e.g. 57@0:2.5,60@0:2.5
//   params: comma list of id=normalized, sent in the first block ("-" for none),
//           or a .vstpreset file to load first
//   releaseSec: when the notes are let go (0 = never)
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "public.sdk/source/vst/vstpresetfile.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

int main (int argc, char** argv)
{
	if (argc < 7) { fprintf (stderr, "usage: see source\n"); return 1; }
	const double sr = 48000;
	const int inCh = argc > 7 ? atoi (argv[7]) : 2, block = argc > 8 ? atoi (argv[8]) : 512;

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

	SpeakerArrangement in = inCh == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo, out = SpeakerArr::kStereo;
	if (proc->setBusArrangements (&in, 1, &out, 1) != kResultTrue) fprintf (stderr, "bus arrangement refused\n");
	ProcessSetup setup {kRealtime, kSample32, block, sr};
	proc->setupProcessing (setup);
	comp->activateBus (kAudio, kInput, 0, true);
	comp->activateBus (kAudio, kOutput, 0, true);
	comp->activateBus (kEvent, kInput, 0, true);
	comp->setActive (true);
	proc->setProcessing (true);

	FILE* f = fopen (argv[2], "rb");
	std::vector<float> voice; float x;
	while (fread (&x, 4, 1, f) == 1) voice.push_back (x);
	fclose (f);

	const long releaseAt = (long)(atof (argv[6]) * sr);
	struct Note { int pitch; long on, off; };
	std::vector<Note> notes;
	{ std::stringstream ss (argv[4]); std::string t;
	  while (std::getline (ss, t, ',')) {
		const auto at = t.find ('@');
		if (at == std::string::npos) { notes.push_back ({atoi (t.c_str ()), 0, releaseAt}); continue; }
		const auto colon = t.find (':', at);
		notes.push_back ({atoi (t.substr (0, at).c_str ()), std::lround (atof (t.substr (at + 1, colon - at - 1).c_str ()) * sr),
		                  colon == std::string::npos ? 0 : std::lround (atof (t.substr (colon + 1).c_str ()) * sr)});
	  } }
	std::vector<std::pair<int, double>> params;
	const std::string p5 = argv[5];
	if (p5.size () > 10 && p5.substr (p5.size () - 10) == ".vstpreset") {
		IBStream* st = FileStream::open (argv[5], "rb");
		FUID cid; cid.fromString ("6B6E696674794861726D6F6E69657331");
		if (!st || !PresetFile::loadPreset (st, cid, comp)) { fprintf (stderr, "preset load failed\n"); return 1; }
		st->release ();
	} else if (p5 != "-") {
		std::stringstream ss (argv[5]); std::string t;
		while (std::getline (ss, t, ',')) { auto eq = t.find ('='); params.push_back ({atoi (t.substr (0, eq).c_str ()), atof (t.substr (eq + 1).c_str ())}); }
	}

	HostProcessData data;
	data.prepare (*comp, 0, kSample32); // 0: we pass our own buffers
	std::vector<float> inL (block), inR (block), outL (block), outR (block), result;
	float* ins[2] = {inL.data (), inR.data ()};
	float* outs[2] = {outL.data (), outR.data ()};
	data.setChannelBuffers (kInput, 0, ins, inCh);
	data.setChannelBuffers (kOutput, 0, outs, 2);
	EventList events;
	ParameterChanges changes;
	data.inputEvents = &events;
	data.inputParameterChanges = &changes;

	for (long pos = 0; pos + block <= (long)voice.size (); pos += block) {
		events.clear (); changes.clearQueue ();
		if (pos == 0)
			for (auto& [id, v] : params) { int32 qi, pi; changes.addParameterData (id, qi)->addPoint (0, v, pi); }
		// this block's note offs and ons, in time order, offs first
		std::vector<std::pair<long, Event>> due;
		for (const auto& n : notes) {
			if (n.off > 0 && n.off >= pos && n.off < pos + block) {
				Event e {}; e.type = Event::kNoteOffEvent; e.sampleOffset = (int32)(n.off - pos);
				e.noteOff.pitch = (int16)n.pitch; e.noteOff.noteId = -1;
				due.push_back ({(n.off - pos) * 2, e});
			}
			if (n.on >= pos && n.on < pos + block) {
				Event e {}; e.type = Event::kNoteOnEvent; e.sampleOffset = (int32)(n.on - pos);
				e.noteOn.pitch = (int16)n.pitch; e.noteOn.velocity = 0.8f; e.noteOn.noteId = -1;
				due.push_back ({(n.on - pos) * 2 + 1, e});
			}
		}
		std::stable_sort (due.begin (), due.end (), [] (const auto& a, const auto& b) { return a.first < b.first; });
		for (auto& d : due) events.addEvent (d.second);
		for (int i = 0; i < block; i++) inL[i] = inR[i] = voice[pos + i];
		data.numSamples = block;
		if (proc->process (data) != kResultOk) { fprintf (stderr, "process failed\n"); return 1; }
		for (int i = 0; i < block; i++) { result.push_back (outL[i]); result.push_back (outR[i]); }
	}
	proc->setProcessing (false);
	comp->setActive (false);
	data.unprepare ();
	comp->terminate ();

	f = fopen (argv[3], "wb");
	fwrite (result.data (), 4, result.size (), f);
	fclose (f);
	return 0;
}
