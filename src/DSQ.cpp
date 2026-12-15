#include "plugin.hpp"
#include <algorithm>
#include <cstdint>
#include <array>
#include <cmath>
#include <random>
#include <string>
#include <vector>

static std::vector<bool> dsqEuclidean(int steps, int fills, int rotation) {
	std::vector<bool> pattern(steps, false);
	if (steps <= 0) return pattern;
	fills = clamp(fills, 0, steps);
	if (fills == 0) return pattern;
	if (fills >= steps) { std::fill(pattern.begin(), pattern.end(), true); return pattern; }
	int bucket = 0;
	for (int i = 0; i < steps; i++) {
		bucket += fills;
		if (bucket >= steps) {
			bucket -= steps;
			int idx = (i + rotation) % steps;
			pattern[idx] = true;
		}
	}
	return pattern;
}

struct DSQ : Module {
	static constexpr int TRACKS = 8;
	static constexpr int MAX_STEPS = 64;

	enum ParamId {
		CLOCK_SOURCE_PARAM, // 0 internal, 1 external
		BPM_PARAM,
		RUN_PARAM,
		RESET_PARAM,
		LENGTH_PARAM,
		DENSITY_PARAM,
		SWING_PARAM,
		GENERATE_PARAM,
		MUTATE_PARAM,
		CLEAR_PARAM,
		PATTERN_LOCK_PARAM,
		PATTERN_SHIFT_PARAM,
		PATTERN_SHIFT_BARS_PARAM,
		TRACK1_MUTE_PARAM,
		TRACK2_MUTE_PARAM,
		TRACK3_MUTE_PARAM,
		TRACK4_MUTE_PARAM,
		TRACK5_MUTE_PARAM,
		TRACK6_MUTE_PARAM,
		TRACK7_MUTE_PARAM,
		TRACK8_MUTE_PARAM,
		TRACK1_SOLO_PARAM,
		TRACK2_SOLO_PARAM,
		TRACK3_SOLO_PARAM,
		TRACK4_SOLO_PARAM,
		TRACK5_SOLO_PARAM,
		TRACK6_SOLO_PARAM,
		TRACK7_SOLO_PARAM,
		TRACK8_SOLO_PARAM,
		RHYTHM_MODE_PARAM,
		FILLS_PARAM,
		CHANCE_PARAM,
		DEVELOPMENT_PARAM,
		AB_CHANCE_PARAM,
		// Transform System (appended 2026-12-12, ids at end only)
		TRANSFORM_PARAM,
		TRANSFORM_AMOUNT_PARAM,
		TRANSFORM_AUTO_APPLY_PARAM,
		TRANSFORM_APPLY_PARAM,
		TRANSFORM_SEC1_PARAM,
		TRANSFORM_SEC2_PARAM,
		TRANSFORM_SEC3_PARAM,
		// Hit Density (appended 2026-12-15 amendment, id at end only)
		HIT_DENSITY_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CLOCK_INPUT,
		RESET_INPUT,
		RUN_INPUT,
		DENSITY_CV_INPUT,
		TRANSFORM_TRIGGER_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		TRIG1_OUTPUT,
		TRIG2_OUTPUT,
		TRIG3_OUTPUT,
		TRIG4_OUTPUT,
		TRIG5_OUTPUT,
		TRIG6_OUTPUT,
		TRIG7_OUTPUT,
		TRIG8_OUTPUT,
		EOC_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		RUN_LIGHT,
		STEP_LIGHT,
		LIGHTS_LEN
	};

	struct Step {
		bool gate = false;
		float velocity = 0.8f;
		float probability = 1.f;
		// Transform System extensions (additive; defaults = no transform)
		float gateLengthOverride = -1.f;
		float warpOffset = 0.f;
		uint8_t chopParts = 0;
		uint8_t chopGapMask = 0;
		float chopVariation = 0.f;
		uint8_t ornamentType = 0; // 0 none, 1 flam, 2 grace
		float ornamentPos = 0.f;
		float ornamentVel = 0.f;
	};
	struct Track {
		std::array<Step, MAX_STEPS> steps{};
	};

	std::array<Track, TRACKS> tracks{};
	std::array<Track, TRACKS> tracksB{};
	bool usePatternB = false;
	int playIndex = 0;
	double phase = 0.0;
	std::array<int, TRACKS> trigSamplesRemaining{};
	int shiftBarCounter = 0;
	int pendingAction = 0; // 1 gen 2 mutate 3 clear
	float lastStepSeconds = 0.125f;
	double samplesSinceLastStep = 0.0;
	int lastClockSource = -1;
	int pendingStepTrigger = 0;
	int swingStepCount = 0;
	std::array<std::array<bool, MAX_STEPS>, TRACKS> turingBits{};
	dsp::SchmittTrigger clockTrigger;
	dsp::SchmittTrigger resetTrigger;
	dsp::SchmittTrigger resetButtonTrigger;
	dsp::SchmittTrigger generateTrigger;
	dsp::SchmittTrigger mutateTrigger;
	dsp::SchmittTrigger clearTrigger;
	dsp::PulseGenerator eocPulse;
	dsp::PulseGenerator stepPulse;
	std::mt19937 rng{std::random_device{}()};
	uint32_t patternEpoch = 1; // bumped whenever stored pattern changes (Hit Density hash stability)

	// ---- Transform System ----
	enum TfKind { TF_RECOMBINE = 0, TF_CHOP, TF_CONNECT, TF_SPAN, TF_WARP, TF_QUANTIZE, TF_ORNAMENT, TF_KIND_LEN };
	struct TfSettings { float sec[3] = {0.f, 0.f, 0.f}; };
	std::array<TfSettings, TF_KIND_LEN> tfSettings{};
	int lastTransform = -1;
	std::array<Track, TRACKS> tfUndoTracks{};
	bool hasTfUndo = false;
	dsp::SchmittTrigger tfApplyTrig, tfTriggerTrig;
	struct ChopState { int repeatsLeft = 0; int timer = 0; int dur = 0; int idx = 0; int total = 0; uint8_t mask = 0; float variation = 0.f; };
	std::array<ChopState, TRACKS> chopStates{};
	struct OrnState { int timer = 0; int repeatsLeft = 0; int spacing = 0; int pulseSamples = 0; };
	std::array<OrnState, TRACKS> ornStates{};

	struct FocusedQuantity : ParamQuantity {
		int slot = 0;
		std::string getDisplayValueString() override {
			auto* m = dynamic_cast<DSQ*>(module);
			if (!m) return "0";
			return m->focusedDisplay(slot, getValue());
		}
		void setDisplayValueString(std::string s) override {
			bool ok = false;
			float v = 0.f;
			const char* c = s.c_str();
			while (*c && !((*c >= '0' && *c <= '9') || *c == '-' || *c == '+')) c++;
			if (*c) { char* end = nullptr; v = std::strtof(c, &end); ok = end != c && std::isfinite(v); }
			if (ok) setValue(utClampfT(v, 0.f, 15.f));
		}
		static float utClampfT(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
	};

	float rnd01() { return std::uniform_real_distribution<float>(0.f, 1.f)(rng); }
	// Stable deterministic hash in [0,1) for Hit Density thinning/ghosts.
	float hitHash(int side, int track, int idx, int salt) {
		uint32_t h = patternEpoch * 2654435761u;
		h ^= (uint32_t)(side + 1) * 40503u;
		h ^= (uint32_t)(track + 1) * 0x9E3779B1u;
		h ^= (uint32_t)(idx + 1) * 0x85EBCA6Bu;
		h ^= (uint32_t)(salt + 1) * 0x27D4EB2Fu;
		h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
		return (float)(h >> 8) / 16777216.f;
	}
	bool lockedNow() { return params[PATTERN_LOCK_PARAM].getValue() > 0.5f; }
	int tfIndex() { return clamp((int) std::round(params[TRANSFORM_PARAM].getValue()), 0, TF_KIND_LEN - 1); }
	float tfAmount() { return clamp(params[TRANSFORM_AMOUNT_PARAM].getValue(), 0.f, 1.f); }
	float secFrac(int slot) { return clamp(params[TRANSFORM_SEC1_PARAM + slot].getValue() / 15.f, 0.f, 1.f); }
	int secIndex(int slot, int maxOpt) {
		return clamp((int) std::round(params[TRANSFORM_SEC1_PARAM + slot].getValue()), 0, std::max(0, maxOpt - 1));
	}
	// Focused secondary roles: 0 selector, 1 percent, 2 steps (raw), 3 not used
	int tfSecRole(int tf, int slot) {
		switch (tf) {
			case TF_RECOMBINE: return slot == 2 ? 2 : 0;
			case TF_CHOP: return slot == 2 ? 1 : 0;
			case TF_CONNECT: return 1;
			case TF_SPAN: return slot == 0 ? 0 : 3;
			case TF_WARP: return slot == 0 ? 0 : 3;
			case TF_QUANTIZE: return slot == 0 ? 0 : 3;
			case TF_ORNAMENT: return slot == 0 ? 0 : 1;
			default: return 3;
		}
	}
	std::string tfSecOption(int tf, int slot, int idx) {
		switch (tf) {
			case TF_RECOMBINE:
				if (slot == 0) { static const char* o[4] = {"Rhythm", "Velocity", "Gate Length", "Track"}; return o[clamp(idx, 0, 3)]; }
				{ static const char* o[3] = {"Shuffle", "Mirror", "Rotate"}; return o[clamp(idx, 0, 2)]; }
			case TF_CHOP:
				if (slot == 0) return std::to_string(idx + 2) + " parts";
				{ static const char* o[3] = {"No gaps", "Drop every 2nd", "Drop every 3rd"}; return o[clamp(idx, 0, 2)]; }
			case TF_SPAN: { static const char* o[3] = {"Legato", "Tenuto", "Staccato"}; return o[clamp(idx, 0, 2)]; }
			case TF_WARP: { static const char* o[4] = {"Accelerando", "Ritardando", "S-Curve", "U-Curve"}; return o[clamp(idx, 0, 3)]; }
			case TF_QUANTIZE: { static const char* o[4] = {"Quarter", "Eighth", "Sixteenth", "Sixteenth Triplet"}; return o[clamp(idx, 0, 3)]; }
			case TF_ORNAMENT: { static const char* o[2] = {"Flam", "Grace notes"}; return o[clamp(idx, 0, 1)]; }
			default: return "";
		}
	}
	int tfSecOptionCount(int tf, int slot) {
		switch (tf) {
			case TF_RECOMBINE: return slot == 0 ? 4 : 3;
			case TF_CHOP: return 3;
			case TF_SPAN: return 3;
			case TF_WARP: return 4;
			case TF_QUANTIZE: return 4;
			case TF_ORNAMENT: return slot == 0 ? 2 : 0;
			default: return 0;
		}
	}
	std::string focusedDisplay(int slot, float v) {
		int tf = tfIndex();
		int role = tfSecRole(tf, slot);
		if (role == 3) return "Not used";
		if (role == 1) return string::f("%d%%", (int) std::round(clamp(v / 15.f, 0.f, 1.f) * 100.f));
		if (role == 2) return string::f("%d", clamp((int) std::round(v), 0, 15));
		int idx = clamp((int) std::round(v), 0, std::max(0, tfSecOptionCount(tf, slot) - 1));
		return tfSecOption(tf, slot, idx);
	}
	void tfSyncSecondaries() {
		int tf = tfIndex();
		if (tf == lastTransform) return;
		if (lastTransform >= 0 && lastTransform < TF_KIND_LEN) {
			for (int s = 0; s < 3; s++)
				tfSettings[(size_t) lastTransform].sec[s] = params[TRANSFORM_SEC1_PARAM + s].getValue();
		}
		for (int s = 0; s < 3; s++)
			params[TRANSFORM_SEC1_PARAM + s].setValue(tfSettings[(size_t) tf].sec[s]);
		lastTransform = tf;
	}
	void saveTfUndo() {
		tfUndoTracks = tracks;
		hasTfUndo = true;
	}
	void undoTransform() {
		if (!hasTfUndo || lockedNow()) return;
		patternEpoch++;
		tracks = tfUndoTracks;
		hasTfUndo = false;
	}

	template <typename T>
	void tfPermute(std::vector<T>& vals, int mode, int rotSteps, float amount) {
		int n = (int) vals.size();
		if (n <= 1) return;
		std::vector<int> part;
		for (int i = 0; i < n; i++) if (rnd01() < amount) part.push_back(i);
		if ((int) part.size() <= 1) return;
		std::vector<T> sub;
		for (int i : part) sub.push_back(vals[(size_t) i]);
		if (mode == 0) {
			for (int i = (int) sub.size() - 1; i > 0; i--) {
				std::uniform_int_distribution<int> d(0, i);
				std::swap(sub[(size_t) i], sub[(size_t) d(rng)]);
			}
		} else if (mode == 1) {
			std::reverse(sub.begin(), sub.end());
		} else {
			int r = ((rotSteps % (int) sub.size()) + (int) sub.size()) % (int) sub.size();
			std::rotate(sub.begin(), sub.begin() + r, sub.end());
		}
		for (size_t k = 0; k < part.size(); k++) vals[(size_t) part[k]] = sub[k];
	}

	void applyTransform() {
		if (lockedNow()) return;
		saveTfUndo();
		patternEpoch++;
		int len = clampLength();
		int tf = tfIndex();
		float amount = tfAmount();
		switch (tf) {
			case TF_RECOMBINE: {
				int dim = secIndex(0, 4);
				int mode = secIndex(1, 3);
				int rot = secIndex(2, 16);
				if (dim == 3) {
					// Track dimension: permute hit ownership among tracks at each step.
					for (int i = 0; i < len; i++) {
						if (rnd01() >= amount) continue;
						std::vector<int> order = {0, 1, 2, 3, 4, 5, 6, 7};
						if (mode == 0) {
							for (int k = 7; k > 0; k--) { std::uniform_int_distribution<int> d(0, k); std::swap(order[(size_t) k], order[(size_t) d(rng)]); }
						} else if (mode == 1) {
							std::reverse(order.begin(), order.end());
						} else {
							std::rotate(order.begin(), order.begin() + (rot % 8), order.end());
						}
						std::array<Step, TRACKS> before;
						for (int t = 0; t < TRACKS; t++) before[(size_t) t] = tracks[t].steps[i];
						for (int t = 0; t < TRACKS; t++) {
							int src = order[(size_t) t];
							tracks[t].steps[i].gate = before[(size_t) src].gate;
							tracks[t].steps[i].velocity = before[(size_t) src].velocity;
							tracks[t].steps[i].gateLengthOverride = before[(size_t) src].gateLengthOverride;
						}
					}
				} else {
					for (int t = 0; t < TRACKS; t++) {
						if (dim == 0) {
							std::vector<float> vals((size_t) len);
							for (int i = 0; i < len; i++) vals[(size_t) i] = tracks[t].steps[i].gate ? 1.f : 0.f;
							tfPermute(vals, mode, rot, amount);
							for (int i = 0; i < len; i++) tracks[t].steps[i].gate = vals[(size_t) i] > 0.5f;
						} else if (dim == 1) {
							std::vector<float> vals((size_t) len);
							for (int i = 0; i < len; i++) vals[(size_t) i] = tracks[t].steps[i].velocity;
							tfPermute(vals, mode, rot, amount);
							for (int i = 0; i < len; i++) tracks[t].steps[i].velocity = clamp(vals[(size_t) i], 0.f, 1.f);
						} else {
							std::vector<float> vals((size_t) len);
							for (int i = 0; i < len; i++) vals[(size_t) i] = tracks[t].steps[i].gateLengthOverride;
							tfPermute(vals, mode, rot, amount);
							for (int i = 0; i < len; i++) tracks[t].steps[i].gateLengthOverride = vals[(size_t) i];
						}
					}
				}
				break;
			}
			case TF_CHOP: {
				int parts = 2 + secIndex(0, 3);
				int gapMode = secIndex(1, 3);
				float variation = secFrac(2);
				uint8_t mask = 0;
				if (gapMode == 1) mask = 0xAA; // drop odd repeats // repeats 1,3 dropped (bit per repeat idx, bit0 = repeat0 kept)
				else if (gapMode == 2) mask = 0x24; // repeats 2,5 dropped
				for (int t = 0; t < TRACKS; t++)
					for (int i = 0; i < len; i++) {
						Step& s = tracks[t].steps[i];
						if (!s.gate) continue;
						if (rnd01() >= amount) continue;
						s.chopParts = (uint8_t) parts;
						s.chopGapMask = mask;
						s.chopVariation = variation;
					}
				break;
			}
			case TF_CONNECT: {
				float density = secFrac(0);
				float spread = secFrac(1);
				float tieChance = secFrac(2);
				for (int t = 0; t < TRACKS; t++) {
					int first = -1, last = -1;
					for (int i = 0; i < len; i++) if (tracks[t].steps[i].gate) { if (first < 0) first = i; last = i; }
					if (first < 0 || last - first < 2) continue;
					float vFirst = tracks[t].steps[first].velocity;
					float vLast = tracks[t].steps[last].velocity;
					for (int i = first + 1; i < last; i++) {
						Step& s = tracks[t].steps[i];
						if (s.gate) continue;
						if (rnd01() >= density * amount) continue;
						float tt = (float) (i - first) / (float) (last - first);
						float v = vFirst + (vLast - vFirst) * tt + (rnd01() - 0.5f) * 2.f * spread * 0.3f;
						s.gate = true;
						s.velocity = clamp(v, 0.08f, 1.f);
						if (rnd01() < tieChance) s.gateLengthOverride = 1.f;
					}
				}
				break;
			}
			case TF_SPAN: {
				int artic = secIndex(0, 3);
				float target = artic == 0 ? 1.f : (artic == 1 ? 0.85f : 0.2f);
				for (int t = 0; t < TRACKS; t++)
					for (int i = 0; i < len; i++) {
						Step& s = tracks[t].steps[i];
						float cur = s.gateLengthOverride >= 0.f ? s.gateLengthOverride : 0.2f;
						s.gateLengthOverride = clamp(cur + (target - cur) * amount, 0.02f, 1.f);
					}
				break;
			}
			case TF_WARP: {
				int curve = secIndex(0, 4);
				for (int t = 0; t < TRACKS; t++)
					for (int i = 0; i < len; i++) {
						float tt = len > 1 ? (float) (i % 16) / 15.f : 0.f;
						float c = 0.f;
						const float pi = 3.14159265f;
						switch (curve) {
							case 0: c = 1.f - tt; break;
							case 1: c = tt; break;
							case 2: c = std::sin(tt * pi); break;
							default: c = 1.f - std::sin(tt * pi); break;
						}
						tracks[t].steps[i].warpOffset = clamp(c * 0.45f * amount, 0.f, 0.5f);
					}
				break;
			}
			case TF_QUANTIZE: {
				int gridSteps = 4 << secIndex(0, 4); // 4, 8, 16, 32 (selector order Quarter/Eighth/Sixteenth/Triplet approx via <<2)
				if (secIndex(0, 4) == 3) gridSteps = 24;
				for (int t = 0; t < TRACKS; t++)
					for (int i = 0; i < len; i++) {
						Step& s = tracks[t].steps[i];
						float keep = 1.f - amount;
						s.warpOffset *= keep;
						s.chopVariation *= keep;
						int spb = 16;
						int onGrid = (gridSteps >= spb) || ((i % spb) % std::max(1, spb / std::max(1, gridSteps)) == 0);
						if (onGrid && amount >= 0.999f) s.warpOffset = 0.f;
					}
				break;
			}
			case TF_ORNAMENT: {
				int type = secIndex(0, 2) + 1; // 1 flam, 2 grace
				float pos = 0.05f + secFrac(1) * 0.8f;
				float vel = secFrac(2);
				for (int t = 0; t < TRACKS; t++)
					for (int i = 0; i < len; i++) {
						Step& s = tracks[t].steps[i];
						if (!s.gate) continue;
						if (rnd01() >= amount) continue;
						s.ornamentType = (uint8_t) type;
						s.ornamentPos = pos;
						s.ornamentVel = vel;
					}
				break;
			}
			default: break;
		}
	}

	DSQ() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configSwitch(CLOCK_SOURCE_PARAM, 0.f, 1.f, 0.f, "Clock Source", {"Internal", "External"});
		configParam(BPM_PARAM, 30.f, 300.f, 120.f, "BPM");
		configSwitch(RUN_PARAM, 0.f, 1.f, 1.f, "Run", {"Off", "On"});
		configButton(RESET_PARAM, "Reset");
		configParam(LENGTH_PARAM, 1.f, 64.f, 16.f, "Length");
		paramQuantities[LENGTH_PARAM]->snapEnabled = true;
		configParam(DENSITY_PARAM, 0.f, 100.f, 55.f, "Density", "%");
		paramQuantities[DENSITY_PARAM]->snapEnabled = true;
		configParam(SWING_PARAM, 0.f, 100.f, 0.f, "Swing", "%");
		paramQuantities[SWING_PARAM]->snapEnabled = true;
		configButton(GENERATE_PARAM, "Generate Pattern");
		configButton(MUTATE_PARAM, "Mutate Pattern");
		configButton(CLEAR_PARAM, "Clear Pattern");
		configSwitch(PATTERN_LOCK_PARAM, 0.f, 1.f, 0.f, "Pattern Lock", {"Off","On"});
		configSwitch(PATTERN_SHIFT_PARAM, 0.f, 1.f, 0.f, "Pattern Shift", {"Off","On"});
		configParam(PATTERN_SHIFT_BARS_PARAM, 1.f, 64.f, 4.f, "Pattern Shift Bars");
		paramQuantities[PATTERN_SHIFT_BARS_PARAM]->snapEnabled = true;
		configSwitch(RHYTHM_MODE_PARAM, 0.f, 2.f, 0.f, "Rhythm Mode", {"Euclidean", "Random", "Turing"});
		configParam(FILLS_PARAM, 0.f, 64.f, 4.f, "Fills");
		paramQuantities[FILLS_PARAM]->snapEnabled = true;
		configParam(CHANCE_PARAM, 0.f, 100.f, 100.f, "Chance", "%");
		paramQuantities[CHANCE_PARAM]->snapEnabled = true;
		configSwitch(DEVELOPMENT_PARAM, 0.f, 4.f, 0.f, "Development", {"Off", "Evolve Every Bar", "Evolve Every 4 Bars", "Build", "Fill Every 4th Bar"});
		configParam(AB_CHANCE_PARAM, 0.f, 100.f, 0.f, "A/B Chance", "%");
		paramQuantities[AB_CHANCE_PARAM]->snapEnabled = true;
		configParam(HIT_DENSITY_PARAM, 0.f, 200.f, 100.f, "Hit Density", "%");
		paramQuantities[HIT_DENSITY_PARAM]->snapEnabled = true;
		configSwitch(TRANSFORM_PARAM, 0.f, 6.f, 0.f, "Transform", {"Recombine", "Chop", "Connect", "Span", "Time Warp", "Quantize", "Ornament"});
		configParam(TRANSFORM_AMOUNT_PARAM, 0.f, 1.f, 1.f, "Transform Amount", " %", 0.f, 100.f);
		configSwitch(TRANSFORM_AUTO_APPLY_PARAM, 0.f, 1.f, 0.f, "Transform Auto-Apply", {"Off", "On"});
		configButton(TRANSFORM_APPLY_PARAM, "Apply transformation");
		configParam<FocusedQuantity>(TRANSFORM_SEC1_PARAM, 0.f, 15.f, 0.f, "Transform option 1");
		configParam<FocusedQuantity>(TRANSFORM_SEC2_PARAM, 0.f, 15.f, 0.f, "Transform option 2");
		configParam<FocusedQuantity>(TRANSFORM_SEC3_PARAM, 0.f, 15.f, 1.f, "Transform option 3");
		for (int s = 0; s < 3; s++) {
			getParamQuantity(TRANSFORM_SEC1_PARAM + s)->snapEnabled = true;
			dynamic_cast<FocusedQuantity*>(getParamQuantity(TRANSFORM_SEC1_PARAM + s))->slot = s;
		}
		auto setTf = [this](int k, float a, float b, float c) {
			tfSettings[(size_t) k].sec[0] = a;
			tfSettings[(size_t) k].sec[1] = b;
			tfSettings[(size_t) k].sec[2] = c;
		};
		setTf(TF_RECOMBINE, 0.f, 0.f, 1.f);
		setTf(TF_CHOP, 0.f, 0.f, 0.f);
		setTf(TF_CONNECT, 8.f, 8.f, 8.f);
		setTf(TF_SPAN, 0.f, 0.f, 0.f);
		setTf(TF_WARP, 0.f, 0.f, 0.f);
		setTf(TF_QUANTIZE, 2.f, 0.f, 0.f);
		setTf(TF_ORNAMENT, 0.f, 5.f, 8.f);
		lastTransform = TF_RECOMBINE;
		for (int i = 0; i < TRACKS; i++) {
			configSwitch(TRACK1_MUTE_PARAM + i, 0.f, 1.f, 0.f, "Track " + std::to_string(i + 1) + " Mute", {"Off","On"});
		}
		for (int i = 0; i < TRACKS; i++) {
			configSwitch(TRACK1_SOLO_PARAM + i, 0.f, 1.f, 0.f, "Track " + std::to_string(i + 1) + " Solo", {"Off","On"});
		}

		configInput(CLOCK_INPUT, "Clock");
		configInput(RESET_INPUT, "Reset");
		configInput(RUN_INPUT, "Run");
		configInput(DENSITY_CV_INPUT, "Density CV");
		configInput(TRANSFORM_TRIGGER_INPUT, "Transform trigger");
		for (int i = 0; i < TRACKS; i++) configOutput(TRIG1_OUTPUT + i, "Track " + std::to_string(i + 1) + " Trigger");
		configOutput(EOC_OUTPUT, "End of Cycle");

		generatePattern();
	}

	void onReset() override {
		doReset();
		for (auto& tr : tracks) for (auto& s : tr.steps) s = Step();
		for (auto& tr : tracksB) for (auto& s : tr.steps) s = Step();
		usePatternB = false;
		shiftBarCounter = 0;
		hasTfUndo = false;
		lastTransform = 0;
		for (auto& cs : chopStates) cs = ChopState();
		for (auto& os : ornStates) os = OrnState();
	}

	void onRandomize() override {
		if (params[PATTERN_LOCK_PARAM].getValue() > 0.5f) return;
		generatePattern();
	}

	int clampLength() {
		return clamp((int)std::round(params[LENGTH_PARAM].getValue()), 1, 64);
	}

	float densityValue() {
		float d = params[DENSITY_PARAM].getValue();
		if (inputs[DENSITY_CV_INPUT].isConnected()) d += inputs[DENSITY_CV_INPUT].getVoltage() * 10.f;
		return clamp(d, 0.f, 100.f);
	}

	static float trackWeight(int track) {
		// Kick/snare/hat biased like a basic drum pattern
		switch (track) {
			case 0: return 0.35f; // kick
			case 1: return 0.28f; // snare
			case 2: return 0.75f; // hat
			case 3: return 0.20f; // clap
			default: return 0.22f;
		}
	}

	void generatePattern() {
		patternEpoch++;
		int len = clampLength();
		float dens = densityValue() / 100.f;
		int fills = clamp((int)std::round(params[FILLS_PARAM].getValue()), 0, 64);
		int mode = (int)std::round(params[RHYTHM_MODE_PARAM].getValue());
		std::uniform_real_distribution<float> uni(0.f, 1.f);
		for (int t = 0; t < TRACKS; t++) {
			std::vector<bool> pattern(len, false);
			if (mode == 0) {
				pattern = dsqEuclidean(len, std::min(fills, len), t); // rotation per track like virack
			} else if (mode == 2) {
				// Turing: seed random register (classic Turing-style loop). Density controls change probability during playback.
				for (int i = 0; i < len; i++) pattern[i] = uni(rng) < 0.5f;
			} else {
				for (int i = 0; i < len; i++) pattern[i] = uni(rng) < dens;
			}
			for (int i = 0; i < len; i++) turingBits[t][i] = pattern[i];
			for (int i = len; i < MAX_STEPS; i++) turingBits[t][i] = false;
			for (int i = 0; i < MAX_STEPS; i++) {
				Step& s = tracks[t].steps[i];
				if (i >= len) { s = Step(); continue; }
				s.gate = pattern[i];
				s.velocity = 0.8f;
				s.probability = 1.f;
			}
		}
		// Create pattern B as a variation for A/B.
		tracksB = tracks;
		for (int t = 0; t < TRACKS; t++) {
			for (int i = 0; i < len; i++) {
				if (uni(rng) < 0.2f) tracksB[t].steps[i].gate = !tracksB[t].steps[i].gate;
			}
		}
		shiftBarCounter = 0;
	}

	void mutatePattern() {
		patternEpoch++;
		int len = clampLength();
		float dens = densityValue() / 100.f;
		std::uniform_real_distribution<float> uni(0.f, 1.f);
		for (int t = 0; t < TRACKS; t++) {
			for (int i = 0; i < len; i++) {
				if (uni(rng) < 0.18f) {
					Step& s = tracks[t].steps[i];
					s.gate = (uni(rng) < clamp(dens * trackWeight(t) + (uni(rng)-0.5f)*0.2f, 0.f, 1.f));
					s.velocity = clamp(s.velocity + (uni(rng)-0.5f)*0.25f, 0.1f, 1.f);
				}
			}
		}
	}

	void clearPattern() {
		patternEpoch++;
		for (auto& t : tracks) for (auto& s : t.steps) s = Step();
		shiftBarCounter = 0;
	}

	void doReset() {
		playIndex = 0;
		phase = 0.0;
		trigSamplesRemaining.fill(0);
		eocPulse.reset();
		stepPulse.reset();
		samplesSinceLastStep = 0.0;
		pendingStepTrigger = 0;
		swingStepCount = 0;
	}

	void process(const ProcessArgs& args) override {
		tfSyncSecondaries();
		if (tfApplyTrig.process(params[TRANSFORM_APPLY_PARAM].getValue())) applyTransform();
		if (tfTriggerTrig.process(inputs[TRANSFORM_TRIGGER_INPUT].getVoltage())) applyTransform();
		if (generateTrigger.process(params[GENERATE_PARAM].getValue())) pendingAction = 1;
		if (mutateTrigger.process(params[MUTATE_PARAM].getValue())) pendingAction = 2;
		if (clearTrigger.process(params[CLEAR_PARAM].getValue())) pendingAction = 3;
		if (pendingAction != 0) {
			bool locked = params[PATTERN_LOCK_PARAM].getValue() > 0.5f;
			if (pendingAction == 1 && !locked) generatePattern();
			else if (pendingAction == 2 && !locked) mutatePattern();
			else if (pendingAction == 3 && !locked) clearPattern();
			pendingAction = 0;
		}

		bool run = params[RUN_PARAM].getValue() > 0.5f;
		if (inputs[RUN_INPUT].isConnected()) run = inputs[RUN_INPUT].getVoltage() >= 1.f;
		lights[RUN_LIGHT].setBrightness(run ? 1.f : 0.f);

		bool resetInputTriggered = resetTrigger.process(inputs[RESET_INPUT].getVoltage());
		bool doResetNow = resetButtonTrigger.process(params[RESET_PARAM].getValue());
		if (inputs[RESET_INPUT].isConnected()) doResetNow = doResetNow || resetInputTriggered;
		if (doResetNow) doReset();

		int len = clampLength();
		int clockSource = (int)std::round(params[CLOCK_SOURCE_PARAM].getValue());
		if (clockSource != lastClockSource) {
			phase = 0.0;
			samplesSinceLastStep = 0.0;
			pendingStepTrigger = 0;
			lastClockSource = clockSource;
		}
		float bpm = clamp(params[BPM_PARAM].getValue(), 30.f, 300.f);
		float fallbackStepSeconds = 60.f / bpm / 4.f;
		bool extClockEdge = clockTrigger.process(inputs[CLOCK_INPUT].getVoltage());
		bool stepNow = false;
		if (run) {
			if (clockSource == 0) {
				double hz = (double)bpm / 60.0 * 4.0; // 16th notes
				phase += hz * args.sampleTime;
				if (phase >= 1.0) { phase -= 1.0; stepNow = true; }
			} else {
				if (extClockEdge) stepNow = true;
			}
		} else {
			phase = 0.0;
			pendingStepTrigger = 0;
			samplesSinceLastStep = 0.0;
			trigSamplesRemaining.fill(0);
			for (auto& cs : chopStates) cs = ChopState();
			for (auto& os : ornStates) os = OrnState();
		}

		samplesSinceLastStep += 1.0;
		auto fireStep = [&]() {
			int prev = playIndex;
			playIndex = (playIndex + 1) % len;
			if ((playIndex == 0 && prev != 0) || len == 1) {
				eocPulse.trigger(0.001f);
				// A/B Bernoulli choice on each cycle.
				float abChance = clamp(params[AB_CHANCE_PARAM].getValue(), 0.f, 100.f) / 100.f;
				std::uniform_real_distribution<float> uniAB(0.f, 1.f);
				usePatternB = (abChance > 0.f) && (uniAB(rng) < abChance);
			}
			// Pattern shift / development: count 16-step bars.
			bool shiftEnabled = params[PATTERN_SHIFT_PARAM].getValue() > 0.5f;
			bool locked = params[PATTERN_LOCK_PARAM].getValue() > 0.5f;
			if (!locked) {
				shiftBarCounter++;
				int bars = clamp((int)std::round(params[PATTERN_SHIFT_BARS_PARAM].getValue()), 1, 64);
				int threshold = bars * 16;
				int dev = (int)std::round(params[DEVELOPMENT_PARAM].getValue());
				bool isBarBoundary = (shiftBarCounter % 16) == 0;
				int barNumber = shiftBarCounter / 16;
				if (dev == 1 && isBarBoundary) { mutatePattern(); }
				else if (dev == 2 && isBarBoundary && (barNumber % 4) == 0) { mutatePattern(); }
				else if (dev == 3 && isBarBoundary) {
					// Build: gradually add hits.
					std::uniform_real_distribution<float> uniD(0.f, 1.f);
					int lenNow = clampLength();
					for (int t = 0; t < TRACKS; t++) for (int i = 0; i < lenNow; i++) if (!tracks[t].steps[i].gate && uniD(rng) < 0.08f) tracks[t].steps[i].gate = true;
				}
				else if (dev == 4 && isBarBoundary && (barNumber % 4) == 0) {
					mutatePattern(); mutatePattern();
				}
				if (shiftEnabled && shiftBarCounter >= threshold) {
					shiftBarCounter = 0;
					generatePattern();
				}
				// Transform Auto-Apply: commit at the cycle boundary, after any
				// Pattern Shift regeneration above, before the new cycle plays.
				if (params[TRANSFORM_AUTO_APPLY_PARAM].getValue() > 0.5f)
					applyTransform();
			}
			stepPulse.trigger(0.001f);

			float stepSeconds = (clockSource == 0) ? fallbackStepSeconds : lastStepSeconds;
			int trigSamples = std::max(1, (int)std::round(stepSeconds * 0.2f * args.sampleRate));
			(void) trigSamples; // per-track durations below supersede the fixed 20% pulse
			std::uniform_real_distribution<float> uni(0.f, 1.f);
			int mode = (int)std::round(params[RHYTHM_MODE_PARAM].getValue());
			float dens = densityValue() / 100.f;
			bool anySolo = false;
			for (int t = 0; t < TRACKS; t++) {
				if (params[TRACK1_SOLO_PARAM + t].getValue() > 0.5f) { anySolo = true; break; }
			}
			for (int t = 0; t < TRACKS; t++) {
				bool muted = params[TRACK1_MUTE_PARAM + t].getValue() > 0.5f;
				bool solo = params[TRACK1_SOLO_PARAM + t].getValue() > 0.5f;
				bool enabledTrack = anySolo ? solo : !muted;
				int idx = clamp(playIndex, 0, 63);
				const auto& srcTracks = usePatternB ? tracksB : tracks;
				bool gate = srcTracks[t].steps[idx].gate;
				if (mode == 2) {
					// Classic Turing-style behavior: read current bit, then maybe flip it for next loop.
					// Density 0 = locked, 100 = fully random flips.
					gate = turingBits[t][idx];
					if (uni(rng) < dens) turingBits[t][idx] = !turingBits[t][idx];
					tracks[t].steps[idx].gate = turingBits[t][idx];
				}
				const Step& s = srcTracks[t].steps[idx];
				float chance = clamp(params[CHANCE_PARAM].getValue(), 0.f, 100.f) / 100.f;
				// Hit Density (live, deterministic, non-destructive):
				// <100% thins stored hits by stable hash; >100% adds ghost
				// hits on empty steps by a second stable hash.
				float hitDensity = clamp(params[HIT_DENSITY_PARAM].getValue(), 0.f, 200.f) / 100.f;
				int hdSide = usePatternB ? 1 : 0;
				bool hdPass = gate
					? (hitDensity >= 1.f || hitHash(hdSide, t, idx, 1) < hitDensity)
					: (hitDensity > 1.f && hitHash(hdSide, t, idx, 2) < hitDensity - 1.f);
				bool fire = enabledTrack && hdPass && (uni(rng) < s.probability) && (uni(rng) < chance);
				float gateFrac = s.gateLengthOverride >= 0.f ? clamp(s.gateLengthOverride, 0.02f, 1.f) : 0.2f;
				int tSamples = std::max(1, (int) std::round(stepSeconds * gateFrac * args.sampleRate));
				if (fire && s.chopParts > 1) {
					int totalSamples = std::max(1, (int) std::round(stepSeconds * args.sampleRate));
					int subDur = std::max(1, totalSamples / s.chopParts);
					tSamples = std::max(1, (int) (subDur * 0.8f));
					ChopState cs;
					cs.total = s.chopParts;
					cs.idx = 1;
					cs.repeatsLeft = s.chopParts - 1;
					cs.dur = subDur;
					cs.timer = subDur;
					cs.mask = s.chopGapMask;
					cs.variation = s.chopVariation;
					chopStates[t] = cs;
				} else {
					chopStates[t].repeatsLeft = 0;
				}
				trigSamplesRemaining[t] = fire ? tSamples : 0;
			}
			// Ornament pre-hits for the NEXT step (scheduled during this step).
			{
				int stepTotal = std::max(1, (int) std::round(stepSeconds * args.sampleRate));
				int nIdx = (playIndex + 1) % len;
				for (int t = 0; t < TRACKS; t++) {
					const Step& ns = tracks[t].steps[clamp(nIdx, 0, 63)];
					if (ns.gate && ns.ornamentType > 0) {
						int repeats = ns.ornamentType == 2 ? 3 : 1;
						int lead = std::max(1, (int) std::round(ns.ornamentPos * (float) stepTotal));
						OrnState os;
						os.repeatsLeft = repeats;
						os.spacing = std::max(1, lead / repeats);
						os.timer = std::max(1, stepTotal - lead);
						os.pulseSamples = std::max(1, stepTotal / 12);
						ornStates[t] = os;
					} else {
						ornStates[t].repeatsLeft = 0;
					}
				}
			}
		};

		if (stepNow) {
			float measured = (float)(samplesSinceLastStep / std::max(1.f, args.sampleRate));
			if (measured >= 0.001f && measured <= 10.f) lastStepSeconds = measured;
			else lastStepSeconds = fallbackStepSeconds;
			samplesSinceLastStep = 0.0;
			swingStepCount++;

			float swing = clamp(params[SWING_PARAM].getValue(), 0.f, 100.f) / 100.f;
			int delaySamples = 0;
			if ((swingStepCount % 2) == 0 && swing > 0.f) {
				delaySamples = (int)std::round(lastStepSeconds * 0.33f * swing * args.sampleRate);
			}
			{
				int targetIdx = (playIndex + 1) % len;
				float warp = tracks[0].steps[clamp(targetIdx, 0, 63)].warpOffset;
				if (warp > 0.f)
					delaySamples += (int) std::round(clamp(warp, 0.f, 1.f) * lastStepSeconds * args.sampleRate);
			}
			pendingStepTrigger = std::max(0, delaySamples);
			if (pendingStepTrigger == 0) {
				fireStep();
			}
		}
		if (pendingStepTrigger > 0) {
			pendingStepTrigger--;
			if (pendingStepTrigger == 0 && run) {
				fireStep();
			}
		}

		if (run) {
			for (int t = 0; t < TRACKS; t++) {
				ChopState& cs = chopStates[t];
				if (cs.repeatsLeft > 0) {
					cs.timer--;
					if (cs.timer <= 0) {
						bool dropped = (cs.mask >> cs.idx) & 1;
						if (!dropped)
							trigSamplesRemaining[t] = std::max(trigSamplesRemaining[t], std::max(1, (int) (cs.dur * 0.8f)));
						cs.idx++;
						cs.repeatsLeft--;
						if (cs.repeatsLeft > 0) {
							float jit = 1.f + (rnd01() - 0.5f) * 2.f * cs.variation;
							cs.timer = std::max(1, (int) (cs.dur * jit));
						}
					}
				}
				OrnState& os = ornStates[t];
				if (os.repeatsLeft > 0) {
					os.timer--;
					if (os.timer <= 0) {
						trigSamplesRemaining[t] = std::max(trigSamplesRemaining[t], os.pulseSamples);
						os.repeatsLeft--;
						os.timer = os.spacing;
					}
				}
			}
		}
		for (int t = 0; t < TRACKS; t++) {
			bool on = run && trigSamplesRemaining[t] > 0;
			if (trigSamplesRemaining[t] > 0) trigSamplesRemaining[t]--;
			outputs[TRIG1_OUTPUT + t].setVoltage(on ? 10.f : 0.f);
		}
		outputs[EOC_OUTPUT].setVoltage(eocPulse.process(args.sampleTime) ? 10.f : 0.f);
		lights[STEP_LIGHT].setBrightness(stepPulse.process(args.sampleTime) ? 1.f : 0.f);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "playIndex", json_integer(playIndex));
		json_object_set_new(rootJ, "shiftBarCounter", json_integer(shiftBarCounter));
		json_t* tracksJ = json_array();
		for (int t = 0; t < TRACKS; t++) {
			json_t* tJ = json_object();
			json_t* stepsJ = json_array();
			for (int i = 0; i < MAX_STEPS; i++) {
				json_t* sJ = json_object();
				json_object_set_new(sJ, "gate", json_boolean(tracks[t].steps[i].gate));
				json_object_set_new(sJ, "velocity", json_real(tracks[t].steps[i].velocity));
				json_object_set_new(sJ, "probability", json_real(tracks[t].steps[i].probability));
				json_object_set_new(sJ, "gl", json_real(tracks[t].steps[i].gateLengthOverride));
				json_object_set_new(sJ, "warp", json_real(tracks[t].steps[i].warpOffset));
				json_object_set_new(sJ, "chop", json_integer(tracks[t].steps[i].chopParts));
				json_object_set_new(sJ, "chopMask", json_integer(tracks[t].steps[i].chopGapMask));
				json_object_set_new(sJ, "chopVar", json_real(tracks[t].steps[i].chopVariation));
				json_object_set_new(sJ, "ornType", json_integer(tracks[t].steps[i].ornamentType));
				json_object_set_new(sJ, "ornPos", json_real(tracks[t].steps[i].ornamentPos));
				json_object_set_new(sJ, "ornVel", json_real(tracks[t].steps[i].ornamentVel));
				json_array_append_new(stepsJ, sJ);
			}
			json_object_set_new(tJ, "steps", stepsJ);
			json_array_append_new(tracksJ, tJ);
		}
		json_object_set_new(rootJ, "tracks", tracksJ);
		json_t* tfJ = json_object();
		json_t* secJ = json_array();
		for (int k = 0; k < TF_KIND_LEN; k++) {
			json_t* o = json_array();
			for (int s = 0; s < 3; s++) json_array_append_new(o, json_real(tfSettings[(size_t) k].sec[s]));
			json_array_append_new(secJ, o);
		}
		json_object_set_new(tfJ, "sec", secJ);
		json_object_set_new(rootJ, "transform", tfJ);
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		patternEpoch++;
		if (!rootJ) return;
		json_t* pi = json_object_get(rootJ, "playIndex");
		if (pi) playIndex = clamp((int)json_integer_value(pi), 0, MAX_STEPS - 1);
		json_t* sb = json_object_get(rootJ, "shiftBarCounter");
		if (sb) shiftBarCounter = std::max(0, (int)json_integer_value(sb));
		json_t* tracksJ = json_object_get(rootJ, "tracks");
		if (!tracksJ || !json_is_array(tracksJ)) return;
		size_t tCount = std::min((size_t)TRACKS, json_array_size(tracksJ));
		for (size_t t = 0; t < tCount; t++) {
			json_t* tJ = json_array_get(tracksJ, t);
			if (!tJ) continue;
			json_t* stepsJ = json_object_get(tJ, "steps");
			if (!stepsJ || !json_is_array(stepsJ)) continue;
			size_t sCount = std::min((size_t)MAX_STEPS, json_array_size(stepsJ));
			for (size_t i = 0; i < sCount; i++) {
				json_t* sJ = json_array_get(stepsJ, i);
				if (!sJ) continue;
				json_t* g = json_object_get(sJ, "gate"); if (g) tracks[t].steps[i].gate = json_boolean_value(g);
				json_t* v = json_object_get(sJ, "velocity"); if (v) tracks[t].steps[i].velocity = clamp((float)json_number_value(v), 0.f, 1.f);
				json_t* p = json_object_get(sJ, "probability"); if (p) tracks[t].steps[i].probability = clamp((float)json_number_value(p), 0.f, 1.f);
				json_t* gl = json_object_get(sJ, "gl"); if (gl) tracks[t].steps[i].gateLengthOverride = clamp((float)json_number_value(gl), -1.f, 1.f);
				json_t* wp = json_object_get(sJ, "warp"); if (wp) tracks[t].steps[i].warpOffset = clamp((float)json_number_value(wp), -1.f, 1.f);
				json_t* cp = json_object_get(sJ, "chop"); if (cp) tracks[t].steps[i].chopParts = (uint8_t) clamp((int)json_integer_value(cp), 0, 255);
				json_t* cm = json_object_get(sJ, "chopMask"); if (cm) tracks[t].steps[i].chopGapMask = (uint8_t) clamp((int)json_integer_value(cm), 0, 255);
				json_t* cv2 = json_object_get(sJ, "chopVar"); if (cv2) tracks[t].steps[i].chopVariation = clamp((float)json_number_value(cv2), 0.f, 1.f);
				json_t* ot = json_object_get(sJ, "ornType"); if (ot) tracks[t].steps[i].ornamentType = (uint8_t) clamp((int)json_integer_value(ot), 0, 2);
				json_t* op = json_object_get(sJ, "ornPos"); if (op) tracks[t].steps[i].ornamentPos = clamp((float)json_number_value(op), 0.f, 1.f);
				json_t* ov = json_object_get(sJ, "ornVel"); if (ov) tracks[t].steps[i].ornamentVel = clamp((float)json_number_value(ov), 0.f, 1.f);
			}
		}
		json_t* tfJ = json_object_get(rootJ, "transform");
		if (tfJ && json_is_object(tfJ)) {
			json_t* secJ = json_object_get(tfJ, "sec");
			if (secJ && json_is_array(secJ)) {
				size_t kn = std::min((size_t) TF_KIND_LEN, json_array_size(secJ));
				for (size_t k = 0; k < kn; k++) {
					json_t* o = json_array_get(secJ, k);
					if (!o || !json_is_array(o)) continue;
					size_t sn = std::min((size_t) 3, json_array_size(o));
					for (size_t s = 0; s < sn; s++) {
						json_t* v = json_array_get(o, s);
						if (v && json_is_number(v)) tfSettings[k].sec[s] = clamp((float) json_number_value(v), 0.f, 15.f);
					}
				}
			}
		}
		lastTransform = tfIndex();
		for (int s = 0; s < 3; s++)
			params[TRANSFORM_SEC1_PARAM + s].setValue(tfSettings[(size_t) lastTransform].sec[s]);
	}
};

struct DSQWidget : ModuleWidget {
	DSQWidget(DSQ* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/DSQ.svg")));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		float x1=10.f,x2=28.f,x3=46.f,x4=64.f,x5=82.f,x6=100.f,x7=118.f,x8=136.f;

		// Transport / clock
		addParam(createParamCentered<CKSS>(mm2px(Vec(x1, 18)), module, DSQ::CLOCK_SOURCE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x2, 18)), module, DSQ::BPM_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(x3, 18)), module, DSQ::RUN_PARAM));
		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(x3+6, 18)), module, DSQ::RUN_LIGHT));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(x4, 18)), module, DSQ::RESET_PARAM));

		// Pattern / feel
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x5, 18)), module, DSQ::LENGTH_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x6, 18)), module, DSQ::DENSITY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x7, 18)), module, DSQ::SWING_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x8, 18)), module, DSQ::HIT_DENSITY_PARAM));

		// Actions / lock / generation row
		addParam(createParamCentered<VCVButton>(mm2px(Vec(x1, 36)), module, DSQ::GENERATE_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(x2, 36)), module, DSQ::MUTATE_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(x3, 36)), module, DSQ::CLEAR_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(x4, 36)), module, DSQ::PATTERN_LOCK_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(x5, 36)), module, DSQ::PATTERN_SHIFT_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x6, 36)), module, DSQ::PATTERN_SHIFT_BARS_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x7, 36)), module, DSQ::RHYTHM_MODE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x8, 36)), module, DSQ::FILLS_PARAM));

		// Chance / development row (own band, clear of the mute row below)
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x6, 48)), module, DSQ::DEVELOPMENT_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x7, 48)), module, DSQ::CHANCE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x8, 48)), module, DSQ::AB_CHANCE_PARAM));

		// Transform band (grown panel, 2026-12-12)
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(x1, 59)), module, DSQ::TRANSFORM_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x2, 59)), module, DSQ::TRANSFORM_AMOUNT_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(x3, 59)), module, DSQ::TRANSFORM_AUTO_APPLY_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(x4, 59)), module, DSQ::TRANSFORM_APPLY_PARAM));
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(x5, 59)), module, DSQ::TRANSFORM_SEC1_PARAM));
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(x6, 59)), module, DSQ::TRANSFORM_SEC2_PARAM));
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(x7, 59)), module, DSQ::TRANSFORM_SEC3_PARAM));

		// Mutes
		for (int i = 0; i < 8; i++) {
			float x = 10.f + i * 16.f;
			addParam(createParamCentered<CKSS>(mm2px(Vec(x, 72)), module, DSQ::TRACK1_MUTE_PARAM + i));
		}
		// Solos
		for (int i = 0; i < 8; i++) {
			float x = 10.f + i * 16.f;
			addParam(createParamCentered<CKSS>(mm2px(Vec(x, 82)), module, DSQ::TRACK1_SOLO_PARAM + i));
		}

		// Inputs
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x1, 94)), module, DSQ::CLOCK_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x2, 94)), module, DSQ::RESET_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3, 94)), module, DSQ::RUN_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x4, 94)), module, DSQ::DENSITY_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x5, 94)), module, DSQ::TRANSFORM_TRIGGER_INPUT));

		// Outputs (triggers, then End of Pattern at the trig row end)
		for (int i = 0; i < 8; i++) {
			float x = 10.f + i * 16.f;
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(x, 114)), module, DSQ::TRIG1_OUTPUT + i));
		}
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(x8, 114)), module, DSQ::EOC_OUTPUT));
		addChild(createLightCentered<MediumLight<GreenLight>>(mm2px(Vec(x1, 126)), module, DSQ::STEP_LIGHT));
	}

	void appendContextMenu(Menu* menu) override {
		DSQ* module = dynamic_cast<DSQ*>(this->module);
		if (!module) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Generate pattern", "", [=]() { if (!module->params[DSQ::PATTERN_LOCK_PARAM].getValue()) module->generatePattern(); }));
		menu->addChild(createMenuItem("Mutate pattern", "", [=]() { if (!module->params[DSQ::PATTERN_LOCK_PARAM].getValue()) module->mutatePattern(); }));
		menu->addChild(createMenuItem("Clear pattern", "", [=]() { if (!module->params[DSQ::PATTERN_LOCK_PARAM].getValue()) module->clearPattern(); }));
		menu->addChild(createMenuItem("Undo last transformation", "", [=]() { module->undoTransform(); }));
	}
};

Model* modelDSQ = createModel<DSQ, DSQWidget>("DSQ");
