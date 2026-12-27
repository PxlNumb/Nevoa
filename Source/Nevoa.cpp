#include <juce_audio_utils/juce_audio_utils.h>
using namespace juce;
using APVTS = AudioProcessorValueTreeState;

struct Inst { float ratio[6], amp[6], attack, decay, vibrato, noise; };
static const Inst insts[] = {
  {{1,2,3,4,5,6},              {1,.5f,.33f,.22f,.16f,.12f},   1.0f, 0,    0.001f, 0},  // Aurora
  {{1,2,3,4,5,6},              {.8f,.6f,.9f,.25f,.12f,.2f},   1.0f, 0,    0.006f, .02f}, // Coro
  {{1,2.76f,5.4f,8.93f,2,4},   {1,.4f,.2f,.08f,.3f,.1f},      .01f, 4.0f, 0,      0},  // Cristal
  {{.5f,1,1.5f,2,3,4},         {.8f,1,.5f,.35f,.18f,.1f},     2.0f, 0,    0.0015f,0},  // Abismo
  {{1,2,3,4,6,8},              {.15f,.08f,.04f,0,0,0},        1.5f, 0,    0.003f, 1}   // Vento
};

struct Sound : SynthesiserSound {
  bool appliesToNote(int) override { return true; }
  bool appliesToChannel(int) override { return true; }
};

struct Voice : SynthesiserVoice {
  APVTS& s; ADSR env; Random rng;
  double ph[6][2] {}, lfo[6] {}, vib = 0, freq = 440, t = 0, bend = 1;
  float vel = 0, low[2] {}, band[2] {};
  Voice(APVTS& a) : s(a) {}
  float p(const char* id) { return s.getRawParameterValue(id)->load(); }
  bool canPlaySound(SynthesiserSound*) override { return true; }
  void startNote(int note, float v, SynthesiserSound*, int wheel) override {
    freq = MidiMessage::getMidiNoteInHertz(note); vel = v; t = 0;
    pitchWheelMoved(wheel);
    for (int i = 0; i < 6; ++i) { lfo[i] = rng.nextDouble(); ph[i][0] = rng.nextDouble(); ph[i][1] = rng.nextDouble(); }
    low[0] = low[1] = band[0] = band[1] = 0;
    env.setSampleRate(getSampleRate());
    const auto& in = insts[(int) p("inst")];
    env.setParameters({ p("attack") * in.attack, 0.1f, 1.0f, p("release") });
    env.noteOn();
  }
  void stopNote(float, bool tail) override {
    if (tail) env.noteOff(); else { env.reset(); clearCurrentNote(); }
  }
  void pitchWheelMoved(int w) override { bend = std::pow(2.0, (w - 8192) / 8192.0 * 2.0 / 12.0); }
  void controllerMoved(int, int) override {}
  using SynthesiserVoice::renderNextBlock;
  void renderNextBlock(AudioBuffer<float>& out, int start, int num) override {
    if (! isVoiceActive()) return;
    const auto& in = insts[(int) p("inst")];
    const double sr = getSampleRate(), tau = MathConstants<double>::twoPi;
    const float bright = 0.35f + p("bright") * 0.85f, move = p("move");
    const float f = 2.0f * std::sin(MathConstants<float>::pi * (float) jmin(freq * bend * 2.0, sr * 0.15) / (float) sr);
    for (int n = start; n < start + num; ++n) {
      float x[2] {};
      vib += 4.7 / sr; vib -= std::floor(vib);
      const double pitch = freq * bend * (1.0 + in.vibrato * move * std::sin(tau * vib));
      float tilt = 1.0f;
      for (int i = 0; i < 6; ++i, tilt *= bright) {
        lfo[i] += (0.05 + 0.037 * i) / sr; lfo[i] -= std::floor(lfo[i]);
        const float swell = 1.0f - move * 0.8f * (0.5f + 0.5f * (float) std::sin(tau * lfo[i]));
        float a = in.amp[i] * tilt * swell;
        if (in.decay > 0) a *= (float) std::exp(-t * (1 + i * 0.6) / in.decay);
        for (int c = 0; c < 2; ++c) {
          const double hz = pitch * in.ratio[i] * (1.0 + (c ? 1 : -1) * 0.002 * move * (i + 1) * 0.5);
          ph[i][c] += hz / sr; ph[i][c] -= std::floor(ph[i][c]);
          if (hz < sr * 0.45) x[c] += a * (float) std::sin(tau * ph[i][c]);
        }
      }
      if (in.noise > 0)
        for (int c = 0; c < 2; ++c) {
          low[c] += f * band[c];
          const float high = rng.nextFloat() * 2 - 1 - low[c] - 0.04f * band[c];
          band[c] += f * high;
          x[c] += band[c] * in.noise * 0.12f;
        }
      const float g = env.getNextSample() * vel * 0.11f;
      for (int c = 0; c < 2; ++c) out.addSample(c, n, x[c] * g);
      t += 1.0 / sr;
      if (! env.isActive()) { clearCurrentNote(); break; }
    }
  }
};

struct Shifter {  // oitava acima, dois grãos cruzados
  std::vector<float> buf; int w = 0; float phase = 0, len = 3000;
  void prepare(double sr) { len = (float) sr * 0.09f; buf.assign((size_t) len + 4, 0.0f); w = 0; phase = 0; }
  float process(float x) {
    const int size = (int) buf.size();
    buf[(size_t) w] = x;
    float y = 0;
    for (int k = 0; k < 2; ++k) {
      float ph = phase + 0.5f * k; ph -= std::floor(ph);
      float r = w - (1.0f - ph) * len; if (r < 0) r += size;
      const int i = (int) r % size; const float fr = r - std::floor(r);
      const float g = std::sin(MathConstants<float>::pi * ph);
      y += g * g * (buf[(size_t) i] * (1 - fr) + buf[(size_t) ((i + 1) % size)] * fr);
    }
    phase += 1.0f / len; if (phase >= 1) phase -= 1;
    w = (w + 1) % size;
    return y;
  }
};

static const char* knobs[][2] = { {"attack","Ataque"}, {"release","Cauda"}, {"bright","Brilho"}, {"move","Movimento"},
  {"shimmer","Shimmer"}, {"space","Espaço"}, {"echo","Eco"}, {"volume","Volume"} };

static APVTS::ParameterLayout layout() {
  APVTS::ParameterLayout l;
  l.add(std::make_unique<AudioParameterChoice>(ParameterID{"inst",1}, "Instrumento",
        StringArray{ "Aurora Pad", String::fromUTF8("Coro Etéreo"), "Sinos de Cristal", "Drone Abismo", "Vento Cantante" }, 0));
  const float def[] = { 1.5f, 5.0f, 0.5f, 0.5f, 0.4f, 0.75f, 0.3f, 0.7f };
  for (int i = 0; i < 8; ++i) {
    NormalisableRange<float> r = i == 0 ? NormalisableRange<float>(0.05f, 6.0f) : i == 1 ? NormalisableRange<float>(0.2f, 15.0f) : NormalisableRange<float>(0.0f, 1.0f);
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{knobs[i][0],1}, String::fromUTF8(knobs[i][1]), r, def[i]));
  }
  return l;
}

struct Proc : AudioProcessor {
  APVTS state { *this, nullptr, "nevoa", layout() };
  Synthesiser synth; MidiKeyboardState keys; Reverb reverb; Shifter shL, shR;
  AudioBuffer<float> delay; int dpos = 0; float fbL = 0, fbR = 0;
  Proc() : AudioProcessor(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true)) {
    synth.addSound(new Sound());
    for (int i = 0; i < 16; ++i) synth.addVoice(new Voice(state));
  }
  float p(const char* id) { return state.getRawParameterValue(id)->load(); }
  bool isBusesLayoutSupported(const BusesLayout& b) const override { return b.getMainOutputChannelSet() == AudioChannelSet::stereo(); }
  void prepareToPlay(double sr, int) override {
    synth.setCurrentPlaybackSampleRate(sr); reverb.setSampleRate(sr); reverb.reset();
    shL.prepare(sr); shR.prepare(sr);
    delay.setSize(2, (int) (sr * 0.55)); delay.clear(); dpos = 0; fbL = fbR = 0;
  }
  void releaseResources() override {}
  void processBlock(AudioBuffer<float>& b, MidiBuffer& midi) override {
    ScopedNoDenormals nd; b.clear();
    keys.processNextMidiBuffer(midi, 0, b.getNumSamples(), true);
    synth.renderNextBlock(b, midi, 0, b.getNumSamples());
    const float space = p("space"), echo = p("echo"), shim = p("shimmer"), vol = p("volume");
    Reverb::Parameters rp;
    rp.roomSize = 0.6f + space * 0.38f; rp.damping = 0.35f; rp.width = 1.0f; rp.wetLevel = 0.33f; rp.dryLevel = 0.0f;
    reverb.setParameters(rp);
    auto* L = b.getWritePointer(0); auto* R = b.getWritePointer(1);
    auto* dl = delay.getWritePointer(0); auto* dr = delay.getWritePointer(1);
    for (int n = 0; n < b.getNumSamples(); ++n) {
      const float eL = dl[dpos], eR = dr[dpos];
      dl[dpos] = L[n] + eR * 0.5f; dr[dpos] = eL * 0.5f + R[n] * 0.3f;  // ping-pong
      dpos = (dpos + 1) % delay.getNumSamples();
      const float dryL = L[n] + eL * echo, dryR = R[n] + eR * echo;
      float wl = dryL + fbL, wr = dryR + fbR;
      reverb.processStereo(&wl, &wr, 1);
      fbL = std::tanh(shL.process(wl)) * shim * 0.35f;
      fbR = std::tanh(shR.process(wr)) * shim * 0.35f;
      L[n] = std::tanh((dryL * (1 - space * 0.6f) + wl * space) * vol * 1.4f);
      R[n] = std::tanh((dryR * (1 - space * 0.6f) + wr * space) * vol * 1.4f);
    }
  }
  AudioProcessorEditor* createEditor() override;
  bool hasEditor() const override { return true; }
  const String getName() const override { return "Nevoa"; }
  bool acceptsMidi() const override { return true; }
  bool producesMidi() const override { return false; }
  double getTailLengthSeconds() const override { return 20.0; }
  int getNumPrograms() override { return 1; }
  int getCurrentProgram() override { return 0; }
  void setCurrentProgram(int) override {}
  const String getProgramName(int) override { return {}; }
  void changeProgramName(int, const String&) override {}
  void getStateInformation(MemoryBlock& d) override { if (auto x = state.copyState().createXml()) copyXmlToBinary(*x, d); }
  void setStateInformation(const void* d, int n) override { if (auto x = getXmlFromBinary(d, n)) state.replaceState(ValueTree::fromXml(*x)); }
};

struct Editor : AudioProcessorEditor, Timer {
  ComboBox box; Slider sl[8]; Label lb[8]; MidiKeyboardComponent kb; float t = 0;
  std::unique_ptr<APVTS::ComboBoxAttachment> ba; std::unique_ptr<APVTS::SliderAttachment> sa[8];
  Editor(Proc& pr) : AudioProcessorEditor(pr), kb(pr.keys, MidiKeyboardComponent::horizontalKeyboard) {
    box.addItemList(pr.state.getParameter("inst")->getAllValueStrings(), 1);
    addAndMakeVisible(box);
    ba = std::make_unique<APVTS::ComboBoxAttachment>(pr.state, "inst", box);
    for (int i = 0; i < 8; ++i) {
      sl[i].setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
      sl[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
      sl[i].setPopupDisplayEnabled(true, false, this);
      sl[i].setColour(Slider::rotarySliderFillColourId, Colour(0xff8ff0d8));
      sl[i].setColour(Slider::thumbColourId, Colours::white);
      lb[i].setText(String::fromUTF8(knobs[i][1]), dontSendNotification);
      lb[i].setJustificationType(Justification::centred);
      addAndMakeVisible(sl[i]); addAndMakeVisible(lb[i]);
      sa[i] = std::make_unique<APVTS::SliderAttachment>(pr.state, knobs[i][0], sl[i]);
    }
    addAndMakeVisible(kb);
    setSize(720, 420); startTimerHz(30);
  }
  void timerCallback() override { t += 0.012f; repaint(0, 0, getWidth(), 340); }
  void paint(Graphics& g) override {
    g.setGradientFill(ColourGradient(Colour(0xff0b0f26), 0, 0, Colour(0xff2a1b45), 0, 420, false));
    g.fillAll();
    for (int k = 0; k < 3; ++k) {
      Path wave; wave.startNewSubPath(0, 120.0f + k * 25);
      for (int x = 0; x <= 720; x += 12)
        wave.lineTo((float) x, 120 + k * 25 + 35 * std::sin(x * 0.009f + t * (1 + k * 0.4f) + k * 2));
      g.setColour(Colour::fromHSV(0.45f + k * 0.14f, 0.55f, 1.0f, 0.14f));
      g.strokePath(wave, PathStrokeType(22.0f, PathStrokeType::curved));
    }
    g.setColour(Colours::white.withAlpha(0.9f));
    g.setFont(FontOptions(34.0f));
    g.drawText(String::fromUTF8("n é v o a"), 30, 20, 300, 44, Justification::left);
  }
  void resized() override {
    box.setBounds(470, 28, 220, 30);
    for (int i = 0; i < 8; ++i) {
      sl[i].setBounds(20 + i * 85, 215, 85, 80);
      lb[i].setBounds(20 + i * 85, 295, 85, 22);
    }
    kb.setBounds(0, 340, 720, 80);
  }
};
AudioProcessorEditor* Proc::createEditor() { return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Proc(); }
