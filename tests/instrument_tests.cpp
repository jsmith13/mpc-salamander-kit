// Focused sampler regressions, using the same prepared Content as the plugin.
#include "../src/SalamanderKit.cpp"
#include "dsp/wav.h"

#include <iostream>
#include <stdexcept>
#include <vector>

static thread_local bool audioCallback = false;
static thread_local size_t audioMemoryOperations = 0;

void* operator new(size_t size)
{
    if (audioCallback) ++audioMemoryOperations;
    if (void* result = std::malloc(size ? size : 1)) return result;
    throw std::bad_alloc();
}
void* operator new[](size_t size) { return ::operator new(size); }
void operator delete(void* pointer) noexcept
{
    if (pointer && audioCallback) ++audioMemoryOperations;
    std::free(pointer);
}
void operator delete[](void* pointer) noexcept { ::operator delete(pointer); }
void operator delete(void* pointer, size_t) noexcept { ::operator delete(pointer); }
void operator delete[](void* pointer, size_t) noexcept { ::operator delete(pointer); }

struct Event { int frame; mpc::MidiEvent midi; };

struct LegacyMappingState : mpc::Plugin
{
    bool banks;
    LegacyMappingState(const SalamanderKit& current, int mode, bool includeMapping = false,
                       bool includeBanks = false) : mpc::Plugin(current.info()), banks(includeBanks)
    {
        const int count = includeBanks ? SalamanderKit::CrashSelect :
            includeMapping ? SalamanderKit::KickSound : SalamanderKit::RootNote;
        for (int i = 0; i < count; ++i)
            addParam(i == SalamanderKit::NoteMap ?
                mpc::choiceParam("note_map", "Note Map", includeMapping || includeBanks ?
                    std::vector<std::string>{"Pads", "GM", "C Major"} :
                    std::vector<std::string>{"Pads", "GM"}) : current.param(i));
        set(SalamanderKit::NoteMap, static_cast<float>(mode));
        set(SalamanderKit::Selection, 3);
        set(SalamanderKit::Velocity, 0);
        set(SalamanderKit::LevelRandom, 0);
        set(SalamanderKit::PitchRandom, 0);
        set(SalamanderKit::DelayRandom, 0);
        for (int d = 0; d < 8; ++d) set(SalamanderKit::drumParam(d, SalamanderKit::Pan), 0);
    }
    void saveExtraState(std::vector<uint8_t>& out) override { if (banks) out.push_back(1); }
    void process(mpc::ProcessContext&) override {}
};

struct Version14State : mpc::Plugin
{
    explicit Version14State(const SalamanderKit& current) : mpc::Plugin(current.info())
    {
        for (int i = 0; i < SalamanderKit::PercussionSound; ++i)
        {
            addParam(current.param(i));
            set(i, current.get(i));
        }
    }
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.push_back(2);
        const float mode = getNormalised(SalamanderKit::NoteMap);
        uint32_t bits;
        std::memcpy(&bits, &mode, sizeof(bits));
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(bits >> (i * 8)));
    }
    void process(mpc::ProcessContext&) override {}
};

struct Version18State : mpc::Plugin
{
    explicit Version18State(const SalamanderKit& current) : mpc::Plugin(current.info())
    {
        for (int i = 0; i <= SalamanderKit::SplashNote; ++i)
        {
            addParam(current.param(i));
            set(i, current.get(i));
        }
    }
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.push_back(5);
        const float mode = getNormalised(SalamanderKit::NoteMap);
        uint32_t bits;
        std::memcpy(&bits, &mode, sizeof(bits));
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(bits >> (i * 8)));
    }
    void process(mpc::ProcessContext&) override {}
};

static void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

static std::vector<float> render(SalamanderKit& plugin, int frames, int block,
                                const std::vector<Event>& events,
                                bool playing = false, double ppqStart = 0)
{
    std::vector<float> result;
    result.reserve(static_cast<size_t>(frames) * 2);
    for (int position = 0; position < frames; position += block)
    {
        const int count = std::min(block, frames - position);
        std::vector<float> left(count, 0), right(count, 0);
        float* outputs[] = {left.data(), right.data()};
        std::vector<mpc::MidiEvent> midi;
        for (const auto& event : events)
            if (event.frame >= position && event.frame < position + count)
            {
                midi.push_back(event.midi);
                midi.back().sampleOffset = event.frame - position;
            }
        mpc::ProcessContext ctx;
        ctx.outputs = outputs; ctx.numOutputs = 2; ctx.numFrames = count;
        ctx.midi = midi.data(); ctx.numMidiEvents = static_cast<int>(midi.size());
        ctx.sampleRate = 44100;
        ctx.transport.valid = true; ctx.transport.ppqValid = true;
        ctx.transport.playing = playing;
        ctx.transport.ppqPos = ppqStart + position * 2.0 / 44100;
        audioMemoryOperations = 0;
        audioCallback = true;
        plugin.process(ctx);
        audioCallback = false;
        require(audioMemoryOperations == 0, "Audio callback allocated or released heap memory");
        for (int i = 0; i < count; ++i)
        {
            require(std::isfinite(left[i]) && std::isfinite(right[i]), "Non-finite audio");
            result.push_back(left[i]); result.push_back(right[i]);
        }
    }
    return result;
}

static void stop(SalamanderKit& plugin)
{
    render(plugin, 1, 1, {{0, mpc::MidiEvent::cc(0, 120, 0)}});
}

static std::vector<float> hit(SalamanderKit& plugin, int note, int velocity)
{
    stop(plugin);
    return render(plugin, 2048, 128, {{17, mpc::MidiEvent::noteOn(0, note, velocity)}});
}

static bool silent(const std::vector<float>& audio, int begin = 0)
{
    for (size_t i = static_cast<size_t>(begin) * 2; i < audio.size(); ++i)
        if (audio[i] != 0) return false;
    return true;
}

static void waitForStatus(SalamanderKit& plugin, const char* wanted = "Ready")
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto audio = render(plugin, 64, 64, {});
        const auto status = plugin.displayText(SalamanderKit::KitStatus);
        require(plugin.getBool(SalamanderKit::KitStatus) == (status == "Ready"),
                "Binary ready indicator disagrees with load status");
        if (status == "Loading" || status == "MISSING")
            require(silent(audio), "Loading/failed kit did not mute the callback");
        if (status == wanted) return;
        if (status == "MISSING" && std::strcmp(wanted, "Ready") == 0)
            throw std::runtime_error("Selected kit failed to load");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    throw std::runtime_error("Kit loader did not reach the expected status");
}

using BankBytes = std::array<std::array<size_t, SalamanderKit::kMaxBanks>, SalamanderKit::kDrums>;

static BankBytes referenceBankBytes()
{
    BankBytes result{};
    std::string text;
    require(mpc::readTextFile(mpc::contentPath("kit.txt"), text), "Cannot read bank manifest");
    std::istringstream rows(text);
    std::getline(rows, text);
    int drum, option, layer, low, high, count;
    float gain;
    while (rows >> drum >> option >> layer >> low >> high >> count >> gain)
        for (int hit = 0; hit < count; ++hit)
        {
            const std::string stem = std::to_string(drum) + "_" +
                (option ? std::to_string(option) + "_" : "");
            dsp::WavData sample;
            require(dsp::loadWav(mpc::contentPath("Samples/" + stem + std::to_string(layer) +
                    "_" + std::to_string(hit) + ".wav"), sample), "Cannot read reference bank");
            result[drum][option] += sample.numFrames() * sample.numChannels() * 2;
        }
    return result;
}

static size_t selectedBytes(const SalamanderKit& plugin, const BankBytes& banks)
{
    const int options[] = {plugin.getInt(SalamanderKit::KickSound), plugin.getInt(SalamanderKit::SnareSound),
                          plugin.getInt(SalamanderKit::ClosedHatSound), plugin.getInt(SalamanderKit::OpenHatSound),
                          0, 0, plugin.getInt(SalamanderKit::RideSound), plugin.getInt(SalamanderKit::CrashSelect),
                          plugin.getInt(SalamanderKit::ChinaSelect), 0};
    std::array<std::array<bool, SalamanderKit::kMaxBanks>, SalamanderKit::kDrums> needed{};
    for (int drum = 0; drum < SalamanderKit::kDrums; ++drum) needed[drum][options[drum]] = true;
    needed[1][2] = true;
    needed[2][plugin.getInt(SalamanderKit::PedalSound) + 1] = true;
    needed[3][plugin.getInt(SalamanderKit::SemiSound) + 1] = true;
    needed[3][plugin.getInt(SalamanderKit::OpeningSound) + 1] = true;
    needed[8][2] = true;
    size_t result = 0;
    for (int drum = 0; drum < SalamanderKit::kDrums; ++drum)
        for (int bank = 0; bank < SalamanderKit::kMaxBanks; ++bank)
            if (needed[drum][bank]) result += banks[drum][bank];
    return result;
}

static void checkReferenceAudio(const std::vector<float>& audio, const char* path, float gain,
                               int onset = 37, float master = -12)
{
    dsp::WavData sample;
    require(dsp::loadWav(mpc::contentPath(path), sample), "Cannot read selected reference sample");
    require(!silent(audio), "Selected bank did not play");
    for (int i = 0; i < 1900; ++i)
    {
        const double position = i * sample.sampleRate / 44100;
        const size_t index = static_cast<size_t>(position);
        const float fraction = static_cast<float>(position - index);
        for (int c = 0; c < 2; ++c)
        {
            const auto& channel = sample.channels[sample.numChannels() == 1 ? 0 : c];
            const float expected = (channel[index] + fraction * (channel[index + 1] - channel[index])) *
                dbToGain(gain) * dbToGain(master + 3);
            require(std::fabs(audio[(i + onset) * 2 + c] - expected) < 1e-6f,
                    "Selected bank playback does not match its reference sample/gain");
        }
    }
}

static void checkReferenceHit(SalamanderKit& plugin, int note, const char* path, float gain,
                              int velocity = 127, float master = -12)
{
    plugin.reset();
    checkReferenceAudio(render(plugin, 2048, 128, {{37, mpc::MidiEvent::noteOn(0, note, velocity)}}),
                        path, gain, 37, master);
}

static void checkHatTransitionReference(SalamanderKit& plugin, bool opening, const char* path, int velocity)
{
    using Kit = SalamanderKit;
    const int prime = opening ? 2 : 3, target = opening ? 3 : 2;
    const float level = plugin.get(Kit::drumParam(prime, Kit::Level)), chance = plugin.get(Kit::SemiChance);
    plugin.set(Kit::drumParam(prime, Kit::Level), 0);
    plugin.set(Kit::SemiChance, 100);
    plugin.reset();
    checkReferenceAudio(render(plugin, 2048, 128, {
        {0, mpc::MidiEvent::noteOn(0, plugin.getInt(Kit::noteParam(prime)), 127)},
        {37, mpc::MidiEvent::noteOn(0, plugin.getInt(Kit::noteParam(target)), velocity)}}), path, -13);
    plugin.set(Kit::drumParam(prime, Kit::Level), level);
    plugin.set(Kit::SemiChance, chance);
    plugin.reset();
}

static void neutralVariation(SalamanderKit& plugin)
{
    plugin.set(SalamanderKit::LevelRandom, 0);
    plugin.set(SalamanderKit::PitchRandom, 0);
    plugin.set(SalamanderKit::DelayRandom, 0);
    for (int g = 0; g < SalamanderKit::kGroups; ++g)
    {
        plugin.set(SalamanderKit::groupParam(g, SalamanderKit::GroupVelocity), 0);
        plugin.set(SalamanderKit::groupParam(g, SalamanderKit::GroupDrop), 0);
        for (int p = 0; p < 3; ++p) plugin.set(SalamanderKit::groupParam(g, p), 100);
    }
    for (int i = 0; i < 3; ++i) plugin.set(SalamanderKit::StickChance + i, 0);
    for (int d = 0; d < SalamanderKit::kRoles; ++d)
        plugin.set(SalamanderKit::drumParam(d, SalamanderKit::Pan), 0);
}

static void referenceKit(SalamanderKit& plugin)
{
    using Kit = SalamanderKit;
    plugin.setProgram(0);
    const int parameters[] = {Kit::KickSound, Kit::SnareSound, Kit::ClosedHatSound,
        Kit::OpenHatSound, Kit::RideSound, Kit::CrashSelect, Kit::ChinaSelect, Kit::PercussionSound};
    for (int i = 0; i < 8; ++i) plugin.set(parameters[i], 0);
    plugin.set(Kit::PedalSound, 0);
    plugin.set(Kit::SemiSound, 0);
    plugin.set(Kit::OpeningSound, 1);
    const int notes[] = {72,74,76,77,79,81,83,84,86,88,89,91,93,87};
    for (int d = 0; d < 14; ++d)
        if (Kit::playableRole(d)) plugin.set(Kit::noteParam(d), static_cast<float>(notes[d]));
}

static void checkExpandedSounds(SalamanderKit& plugin)
{
    using Kit = SalamanderKit;
    plugin.setProgram(0);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::Velocity, 0);
    struct Reference { int note; const char* file; float gain; };
    const Reference mapping[] = {
        {72, "Samples/0_2_0.wav", -7}, {79, "Samples/1_3_0.wav", 0},
        {86, "Samples/2_1_0.wav", -15}, {89, "Samples/3_2_0.wav", -12},
        {83, "Samples/4_2_0.wav", -3}, {84, "Samples/5_2_0.wav", -3},
        {93, "Samples/6_1_0.wav", -12}, {98, "Samples/7_1_0.wav", -12},
        {96, "Samples/8_0_0.wav", -10}, {77, "Samples/9_2_0.wav", -6},
        {81, "Samples/1_2_0_0.wav", -11}, {88, "Samples/2_1_0_0.wav", -19},
        {95, "Samples/8_2_1_0.wav", -15}
    };
    for (const auto& item : mapping) checkReferenceHit(plugin, item.note, item.file, item.gain);
    plugin.set(Kit::SemiNote, 91);
    for (int note : {74,76,91})
        require(silent(hit(plugin, note, 127)), "An empty pad triggered a sound or a legacy manual semi key");
    std::cout << "PASS corrected thirteen-note routing and three empty pads against reference recordings\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::Velocity, 0);
    plugin.set(Kit::SplashSound, 1);
    waitForStatus(plugin);
    checkReferenceHit(plugin, 87, "Samples/8_2_0_0.wav", -27, 59);
    checkReferenceHit(plugin, 87, "Samples/8_2_1_0.wav", -15, 60);
    const auto splash = hit(plugin, 87, 127);
    plugin.set(Kit::ChinaSelect, 1);
    waitForStatus(plugin);
    require(splash == hit(plugin, 87, 127), "China choice changed independent splash playback");
    const auto china = hit(plugin, 86, 127);
    const auto bytes = plugin.sampleMemoryBytes();
    const auto banks = referenceBankBytes();
    plugin.set(Kit::SplashSound, 0);
    waitForStatus(plugin);
    plugin.set(Kit::PercussionSound, 0);
    plugin.set(Kit::StickSound, 0);
    plugin.set(Kit::LegacyChinaSelect, 0);
    plugin.set(Kit::LegacyPedalSound, 0);
    plugin.set(Kit::LegacySemiSound, 0);
    waitForStatus(plugin);
    require(splash == hit(plugin, 87, 127) && china == hit(plugin, 86, 127) &&
            plugin.sampleMemoryBytes() == bytes, "Legacy Off values disabled an always-active component");
    for (int d = 0; d < Kit::kRoles; ++d)
        if (Kit::playableRole(d)) require(!silent(hit(plugin, plugin.getInt(Kit::noteParam(d)), 127)),
                "An always-active component became unplayable");
    plugin.set(Kit::SplashSound, 1);
    plugin.set(Kit::ChinaSelect, 0);
    waitForStatus(plugin);
    require(splash == hit(plugin, 87, 127) && !silent(hit(plugin, 86, 127)),
            "First China choice removed an independent component");
    plugin.set(Kit::SplashNote, 90);
    plugin.set(Kit::drumParam(Kit::SplashRole, Kit::Pan), -100);
    plugin.reset();
    const auto leftSplash = hit(plugin, 90, 127);
    require(!silent(leftSplash) && silent(hit(plugin, 87, 127)), "Independent splash note/pan did not apply");
    for (size_t i = 1; i < leftSplash.size(); i += 2)
        require(leftSplash[i] == 0, "Independent splash pan did not mute the opposite output");
    std::cout << "PASS separate China/Splash choices, velocity layers, RAM, notes and pan\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::Velocity, 0);
    const int positions[] = {2,5,1,3,4,6,7};
    for (int bank = 1; bank <= 7; ++bank)
    {
        plugin.set(Kit::OpenHatSound, static_cast<float>(bank));
        plugin.set(Kit::SemiSound, static_cast<float>(bank - 1));
        plugin.set(Kit::OpeningSound, static_cast<float>(bank - 1));
        waitForStatus(plugin);
        const std::string label = "Semi " + std::to_string(positions[bank - 1]);
        require(plugin.displayText(Kit::OpenHatSound) == label && plugin.displayText(Kit::SemiSound) == label,
                "Semi-open labels do not identify their original recording families");
        require(plugin.sampleMemoryBytes() == selectedBytes(plugin, banks),
                "Identical primary/closing/opening banks occupied duplicate PCM buffers");
        for (const auto& entry : std::array<std::pair<int,int>,2>{{{63,0},{64,1}}})
        {
            const std::string file = "Samples/3_" + std::to_string(bank) + "_" +
                std::to_string(entry.second) + "_0.wav";
            checkReferenceHit(plugin, 77, file.c_str(), -13, entry.first);
            checkHatTransitionReference(plugin, true, file.c_str(), entry.first);
            checkHatTransitionReference(plugin, false, file.c_str(), entry.first);
        }
    }
    Version18State previous(plugin);
    previous.set(Kit::LegacyChinaSelect, 2);
    previous.set(Kit::LegacyPedalSound, 2);
    previous.set(Kit::LegacySemiSound, 7);
    previous.set(Kit::SplashSound, 0);
    previous.set(Kit::StickSound, 0);
    previous.set(Kit::PercussionSound, 0);
    const auto saved = previous.internalSaveState();
    require(plugin.internalLoadState(saved.data(), saved.size()), "Previous selectable-bank state did not load");
    waitForStatus(plugin);
    require(plugin.displayText(Kit::ChinaSelect) == "China 2" &&
            plugin.displayText(Kit::PedalSound) == "Foot-stomp" &&
            plugin.displayText(Kit::SemiSound) == "Semi 7" &&
            plugin.sampleMemoryBytes() == selectedBytes(plugin, banks),
            "Removing Off choices reinterpreted an existing sound selection");
    for (int d = 0; d < Kit::kRoles; ++d)
        if (Kit::playableRole(d)) require(!silent(hit(plugin, plugin.getInt(Kit::noteParam(d)), 127)),
                "Previous Off state left a component unplayable");
    std::cout << "PASS all seven semi-open families, directional transitions/layers and shared PCM\n";
}

static void checkHatTransitions(SalamanderKit& plugin)
{
    using Kit = SalamanderKit;
    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::Velocity, 0);
    for (int note : {76,77,91})
    {
        std::vector<Event> steady;
        for (int i = 0; i < 6; ++i) steady.push_back({i * 301, mpc::MidiEvent::noteOn(0, note, 127)});
        plugin.set(Kit::SemiChance, 0);
        plugin.reset();
        const auto plain = render(plugin, 4096, 32, steady);
        plugin.set(Kit::SemiChance, 100);
        plugin.reset();
        require(plain == render(plugin, 4096, 512, steady),
                "Steady hats or explicit pedal notes were replaced with transition samples");
    }
    checkHatTransitionReference(plugin, false, "Samples/3_1_1_0.wav", 127);
    checkHatTransitionReference(plugin, true, "Samples/3_2_1_0.wav", 127);
    plugin.set(Kit::drumParam(2, Kit::Level), 0);
    plugin.set(Kit::HatWindow, 20);
    for (int frame : {881,882})
    {
        plugin.reset();
        const auto audio = render(plugin, 4096, 128, {
            {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {frame, mpc::MidiEvent::noteOn(0, 77, 127)}});
        checkReferenceAudio(audio, frame == 881 ? "Samples/3_2_1_0.wav" : "Samples/3_2_0.wav",
                            frame == 881 ? -13 : -12, frame);
    }
    plugin.set(Kit::SemiChance, 0);
    plugin.reset();
    checkReferenceAudio(render(plugin, 4096, 32, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {100, mpc::MidiEvent::noteOn(0, 77, 127)}}),
        "Samples/3_2_0.wav", -12, 100);
    plugin.set(Kit::SemiChance, 100);
    plugin.reset();
    checkReferenceAudio(render(plugin, 4096, 512, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {50, mpc::MidiEvent::cc(0, 120, 0)},
        {100, mpc::MidiEvent::noteOn(0, 77, 127)}}), "Samples/3_2_0.wav", -12, 100);
    plugin.set(Kit::HatWindow, 200);
    plugin.reset();
    const auto partial = render(plugin, 4096, 32, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {100, mpc::MidiEvent::noteOn(0, 77, 127)}});
    plugin.reset();
    const auto normal = render(plugin, 4096, 512, {{1000, mpc::MidiEvent::noteOn(0, 77, 127)}});
    plugin.reset();
    const auto repeated = render(plugin, 4096, 128, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {100, mpc::MidiEvent::noteOn(0, 77, 127)},
        {1000, mpc::MidiEvent::noteOn(0, 77, 127)}});
    for (size_t i = 0; i < repeated.size(); ++i)
        require(std::fabs(repeated[i] - partial[i] - normal[i]) < 1e-6f,
                "A partial opening prevented the next open hit from settling to its normal sound");
    plugin.reset();
    const auto settling = render(plugin, 4096, 32, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {100, mpc::MidiEvent::noteOn(0, 77, 127)},
        {1000, mpc::MidiEvent::noteOn(0, 76, 127)}});
    require(!silent(settling, 1200) && silent(settling, 2400),
            "Partial closure did not gently damp an older partially open tail");
    plugin.set(Kit::PedalLevel, 0);
    plugin.reset();
    const auto foot = render(plugin, 4096, 512, {
        {0, mpc::MidiEvent::noteOn(0, 76, 127)}, {100, mpc::MidiEvent::noteOn(0, 77, 127)},
        {1000, mpc::MidiEvent::noteOn(0, 91, 127)}});
    require(!silent(foot) && silent(foot, 1250), "Explicit foot closure did not choke a partial opening");
    referenceKit(plugin);
    waitForStatus(plugin);
    std::cout << "PASS contextual closing/opening samples, steady runs, window boundary, bypass/reset and partial-tail damping\n";
}

static void checkHumanization(SalamanderKit& plugin)
{
    using Kit = SalamanderKit;
    checkHatTransitions(plugin);
    mpc::dsp::Xorshift32 random{1234}, untouched{1234};
    require(Kit::variedVelocity(64, 0, random) == 64 && random.next() == untouched.next(),
            "Zero velocity spread consumed randomness");
    for (int velocity : {1, 20, 60, 100, 126, 127})
    {
        random.reseed(1234);
        double sum = 0, squared = 0;
        const float width = std::min(velocity * 0.05f, static_cast<float>(std::min(velocity - 1, 127 - velocity)));
        for (int i = 0; i < 50000; ++i)
        {
            const int varied = Kit::variedVelocity(velocity, 5, random);
            require(varied >= 1 && varied <= 127 && std::abs(varied - velocity) <= std::ceil(width),
                    "Proportional velocity spread exceeded its bounded range");
            sum += varied; squared += (varied - velocity) * (varied - velocity);
        }
        require(std::fabs(sum / 50000 - velocity) < 0.04, "Velocity spread shifted the recorded mean");
        require((velocity == 1 || velocity == 127) ? squared == 0 : squared > 0,
                "Velocity spread did not vary interior velocities or preserve boundary velocities");
    }
    std::cout << "PASS proportional centre-weighted velocity spread, rounding/bounds and zero-draw bypass\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::Velocity, 0);
    plugin.reset();
    const auto plainKick = hit(plugin, 72, 64), plainSnare = hit(plugin, 74, 64);
    plugin.set(Kit::LevelRandom, 3); plugin.set(Kit::PitchRandom, 15); plugin.set(Kit::DelayRandom, 10);
    for (int p = 0; p < 3; ++p) plugin.set(Kit::groupParam(0, p), 0);
    plugin.reset();
    require(plainKick == hit(plugin, 72, 64) && plainSnare != hit(plugin, 74, 64),
            "Group amounts failed to isolate kick from snare variation");

    const auto banks = referenceBankBytes();
    neutralVariation(plugin);
    plugin.set(Kit::StickSound, 1); plugin.set(Kit::PedalSound, 0); plugin.set(Kit::SemiSound, 0);
    waitForStatus(plugin);
    require(plugin.sampleMemoryBytes() == selectedBytes(plugin, banks),
            "Extra articulations loaded unexpected sample buffers");
    checkReferenceHit(plugin, 89, "Samples/1_2_0_0.wav", -11);
    checkReferenceHit(plugin, 91, "Samples/2_1_0_0.wav", -19);
    checkHatTransitionReference(plugin, false, "Samples/3_1_0_0.wav", 63);
    plugin.set(Kit::PedalSound, 1); plugin.set(Kit::SemiSound, 1);
    waitForStatus(plugin);
    checkReferenceHit(plugin, 91, "Samples/2_2_0_0.wav", -20);
    checkHatTransitionReference(plugin, false, "Samples/3_2_0_0.wav", 63);
    plugin.set(Kit::SnareSound, 2); plugin.set(Kit::ClosedHatSound, 2); plugin.set(Kit::OpenHatSound, 2);
    waitForStatus(plugin);
    require(plugin.sampleMemoryBytes() == selectedBytes(plugin, banks),
            "Primary and extra slots duplicated identical PCM banks");
    const auto sharedBytes = plugin.sampleMemoryBytes();
    plugin.set(Kit::StickSound, 0);
    waitForStatus(plugin);
    require(plugin.sampleMemoryBytes() == sharedBytes && !silent(hit(plugin, 74, 64)) &&
            !silent(hit(plugin, 89, 64)), "Legacy Off released shared PCM or disabled side-stick");
    plugin.set(Kit::StickSound, 1);
    waitForStatus(plugin);
    plugin.set(Kit::NoteMap, 1);
    plugin.set(Kit::StickNote, 90);
    require(plugin.getInt(Kit::NoteMap) == 1 && !silent(hit(plugin, 38, 64)) &&
            !silent(hit(plugin, 90, 64)), "Extra note edits lost GM aliases or manual articulation access");
    plugin.set(Kit::StickNote, 89);
    plugin.set(Kit::NoteMap, 3);
    plugin.set(Kit::drumParam(1, Kit::Tune), 2);
    plugin.set(Kit::drumParam(1, Kit::Pan), -40);
    plugin.reset();
    require(hit(plugin, 74, 64) == hit(plugin, 89, 64), "Manual articulation did not inherit parent tune/pan");
    plugin.set(Kit::Selection, 1);
    plugin.reset();
    const auto primaryFirst = hit(plugin, 74, 64);
    require(primaryFirst == hit(plugin, 89, 64), "Shared PCM slots did not start independent selection histories");
    const auto primarySecond = hit(plugin, 74, 64);
    require(primarySecond != primaryFirst && primarySecond == hit(plugin, 89, 64),
            "Shared PCM slots advanced each other's selection histories");
    std::cout << "PASS independent group amounts, manual articulations, inherited controls and shared PCM ownership\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3); plugin.set(Kit::Velocity, 0);
    plugin.set(Kit::StickSound, 1);
    waitForStatus(plugin);
    plugin.reset();
    const auto ghost = hit(plugin, 74, 32), strong = hit(plugin, 74, 110), stick = hit(plugin, 89, 32);
    plugin.set(Kit::StickChance, 25);
    int substitutions = 0;
    for (int i = 0; i < 100; ++i)
    {
        const auto audio = hit(plugin, 74, 32);
        require(audio == ghost || audio == stick, "Automatic side-stick layered or produced an unrelated sound");
        substitutions += audio == stick;
    }
    require(substitutions > 10 && substitutions < 40, "Automatic side-stick probability did not vary quiet hits");
    for (int i = 0; i < 20; ++i)
        require(hit(plugin, 74, 110) == strong, "Protected backbeat was replaced by a side-stick");
    plugin.set(Kit::StickChance, 0);
    for (int i = 0; i < 10; ++i)
        require(hit(plugin, 74, 32) == ghost, "Zero substitution probability still replaced hits");
    plugin.set(Kit::groupParam(1, Kit::GroupDrop), 25);
    int omitted = 0;
    for (int i = 0; i < 100; ++i)
    {
        const auto audio = hit(plugin, 74, 32);
        require(silent(audio) || audio == ghost, "Omission changed surviving hit dynamics");
        omitted += silent(audio);
    }
    require(omitted > 10 && omitted < 40, "Omission probability did not vary quiet hits");
    for (int i = 0; i < 20; ++i)
        require(hit(plugin, 74, 110) == strong, "Protected backbeat was omitted");
    std::cout << "PASS conservative substitutions, zero-chance bypass and protected quiet-hit omissions\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3); plugin.set(Kit::Velocity, 0);
    plugin.set(Kit::PedalSound, 0); plugin.set(Kit::SemiSound, 0);
    waitForStatus(plugin);
    plugin.reset();
    const auto closedHat = hit(plugin, 76, 32), pedalHat = hit(plugin, 91, 32);
    plugin.set(Kit::drumParam(3, Kit::Level), 0);
    plugin.reset();
    auto closingHit = [&] {
        stop(plugin);
        return render(plugin, 2048, 128, {
            {0, mpc::MidiEvent::noteOn(0, 77, 32)}, {17, mpc::MidiEvent::noteOn(0, 76, 32)}});
    };
    plugin.set(Kit::SemiChance, 100);
    const auto semiHat = closingHit();
    plugin.set(Kit::PedalChance, 25); plugin.set(Kit::SemiChance, 25);
    int pedals = 0, semis = 0;
    for (int i = 0; i < 100; ++i)
    {
        const auto audio = closingHit();
        require(audio == closedHat || audio == pedalHat || audio == semiHat,
                "Hat substitution layered articulations or selected an unrelated sound");
        pedals += audio == pedalHat; semis += audio == semiHat;
    }
    require(pedals > 10 && pedals < 40 && semis > 10 && semis < 40,
            "Weighted pedal/semi substitutions did not use both configured probabilities");
    plugin.set(Kit::drumParam(2, Kit::Level), 50);
    plugin.set(Kit::PedalLevel, 50); plugin.set(Kit::SemiLevel, 50);
    plugin.reset();
    auto matches = [](const std::vector<float>& audio, const std::vector<float>& reference, float gain) {
        for (size_t i = 0; i < audio.size(); ++i)
            if (std::fabs(audio[i] - reference[i] * gain) > 1e-6f) return false;
        return true;
    };
    for (int i = 0; i < 20; ++i)
    {
        const auto audio = closingHit();
        require(matches(audio, closedHat, 0.5f) || matches(audio, pedalHat, 0.25f) ||
                matches(audio, semiHat, 0.25f), "Automatic hat ignored source level or extra trim");
    }
    std::cout << "PASS mutually exclusive pedal/semi substitutions with source level and extra trim\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Velocity, 0);
    plugin.set(Kit::LevelRandom, 3); plugin.set(Kit::PitchRandom, 15); plugin.set(Kit::DelayRandom, 10);
    std::vector<Event> cowbellPattern;
    for (int i = 0; i < 24; ++i)
        cowbellPattern.push_back({i * 701, mpc::MidiEvent::noteOn(0, 88, 50)});
    plugin.reset();
    const auto unchangedRandom = render(plugin, 18000, 32, cowbellPattern);
    plugin.set(Kit::groupParam(3, Kit::GroupVelocity), 20);
    plugin.reset();
    require(unchangedRandom == render(plugin, 18000, 32, cowbellPattern),
            "Velocity draws disturbed existing sample/pitch/level/delay streams within the same layer");
    std::cout << "PASS velocity RNG independent of sample selection and pitch/level/delay variation\n";

    plugin.setProgram(6);
    waitForStatus(plugin);
    plugin.set(Kit::Selection, 0);
    plugin.set(Kit::DelayRandom, 10);
    std::vector<Event> pattern;
    for (int i = 0; i < 40; ++i)
        pattern.push_back({i * 701 + 19, mpc::MidiEvent::noteOn(0, Kit::kNotes[i % Kit::kDrums], 20 + i)});
    pattern.push_back({29000, mpc::MidiEvent::cc(0, 120, 0)});
    plugin.reset();
    const auto small = render(plugin, 30000, 32, pattern, true);
    plugin.reset();
    require(small == render(plugin, 30000, 512, pattern, true),
            "Humanization/substitutions/omissions depended on block size");
    require(small != render(plugin, 30000, 128, pattern, true),
            "Evolve repeated the same variations at a loop boundary");
    stop(plugin);
    require(small == render(plugin, 30000, 128, pattern, true),
            "Evolve failed to reproduce the seeded performance on a new transport start");
    plugin.set(Kit::Repeat, 1);
    plugin.reset();
    const auto repeat = render(plugin, 30000, 128, pattern, true);
    require(repeat == render(plugin, 30000, 128, pattern, true), "Repeat did not reset at loop wrap");
    const auto saved = plugin.internalSaveState();
    referenceKit(plugin);
    require(plugin.internalLoadState(saved.data(), saved.size()), "Humanization state failed to restore");
    waitForStatus(plugin);
    plugin.reset();
    require(repeat == render(plugin, 30000, 128, pattern, true) &&
            saved == plugin.internalSaveState(), "Humanization state did not preserve controls, banks and seeded audio");
    std::cout << "PASS evolving/repeating loops, seeded starts, state and block-independent humanization\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(Kit::Selection, 3);
    plugin.set(Kit::SemiSound, 0);
    waitForStatus(plugin);
    plugin.set(Kit::SemiChance, 100);
    plugin.set(Kit::drumParam(2, Kit::Level), 0);
    plugin.reset();
    const auto damped = render(plugin, 4096, 32, {
        {0, mpc::MidiEvent::noteOn(0, 77, 127)}, {1024, mpc::MidiEvent::noteOn(0, 76, 127)}});
    require(!silent(damped, 1245) && silent(damped, 2349),
            "Semi-open articulation did not gently damp earlier fully open ringing");
    plugin.set(Kit::SemiChance, 0);
    plugin.set(Kit::drumParam(2, Kit::Level), 100);
    plugin.set(Kit::OpenHatSound, 1);
    waitForStatus(plugin);
    plugin.reset();
    const auto firstSemi = render(plugin, 4096, 32, {{0, mpc::MidiEvent::noteOn(0, 77, 127)}});
    plugin.reset();
    const auto secondSemi = render(plugin, 4096, 32, {{1024, mpc::MidiEvent::noteOn(0, 77, 127)}});
    plugin.reset();
    const auto semiOverlap = render(plugin, 4096, 32, {
        {0, mpc::MidiEvent::noteOn(0, 77, 127)}, {1024, mpc::MidiEvent::noteOn(0, 77, 127)}});
    for (size_t i = 0; i < semiOverlap.size(); ++i)
        require(std::fabs(semiOverlap[i] - firstSemi[i] - secondSemi[i]) < 1e-6f,
                "Same-openness semi hats incorrectly choked each other");
    plugin.set(Kit::OpenHatSound, 0);
    waitForStatus(plugin);
    plugin.set(Kit::drumParam(2, Kit::Level), 0);
    plugin.set(Kit::groupParam(2, Kit::GroupDrop), 25);
    bool foundDropped = false, foundClosing = false;
    for (int attempt = 0; attempt < 64 && !(foundDropped && foundClosing); ++attempt)
    {
        plugin.set(Kit::Seed, static_cast<float>(1 + attempt * 997));
        plugin.reset();
        const auto open = render(plugin, 4096, 32, {{0, mpc::MidiEvent::noteOn(0, 77, 127)}});
        plugin.reset();
        const auto closing = render(plugin, 4096, 32, {
            {0, mpc::MidiEvent::noteOn(0, 77, 127)}, {1024, mpc::MidiEvent::noteOn(0, 76, 1)}});
        foundDropped |= closing == open;
        foundClosing |= silent(closing, 1245);
    }
    require(foundDropped && foundClosing, "Dropped hat secretly closed the pedal or surviving hat failed to close");
    plugin.set(Kit::PedalLevel, 0);
    for (int attempt = 0; attempt < 24; ++attempt)
    {
        plugin.set(Kit::Seed, static_cast<float>(1 + attempt * 997));
        plugin.reset();
        const auto foot = render(plugin, 4096, 32, {
            {0, mpc::MidiEvent::noteOn(0, 77, 127)}, {1024, mpc::MidiEvent::noteOn(0, 91, 1)}});
        require(silent(foot, 1245), "Explicit pedal closure was omitted by Hats Skip");
    }
    referenceKit(plugin);
    waitForStatus(plugin);
    std::cout << "PASS articulation-aware gentle/full hat damping, overlapping semis and omitted closing events\n";
}

static void checkAssignedNotes(SalamanderKit& plugin)
{
    referenceKit(plugin);
    waitForStatus(plugin);
    require(plugin.get(SalamanderKit::LevelRandom) == 0.25f &&
            plugin.get(SalamanderKit::PitchRandom) == 1.5f &&
            plugin.get(SalamanderKit::DelayRandom) == 0.5f, "Tight variation defaults are incorrect");
    const char* labels[] = {"C4", "D4", "E4", "F4", "G4", "A4", "B4", "C5", "D5", "E5"};
    for (int d = 0; d < SalamanderKit::kDrums; ++d)
        require(plugin.displayText(SalamanderKit::noteParam(d)) == labels[d], "MPC note labels are wrong");
    neutralVariation(plugin);
    plugin.set(SalamanderKit::Selection, 3);
    plugin.set(SalamanderKit::Velocity, 0);
    plugin.reset();
    const auto kick = hit(plugin, 72, 127);
    const auto snare = hit(plugin, 74, 127);
    const size_t bytes = plugin.sampleMemoryBytes();
    plugin.set(SalamanderKit::NoteBase, 85);
    plugin.reset();
    require(plugin.displayText(SalamanderKit::NoteBase) == "C#5" &&
            silent(hit(plugin, 72, 127)) && kick == hit(plugin, 85, 127),
            "Individual note assignment did not move the kick");
    plugin.set(SalamanderKit::NoteBase + 1, 85);
    plugin.reset();
    const auto layered = hit(plugin, 85, 127);
    for (size_t i = 0; i < layered.size(); ++i)
        require(std::fabs(layered[i] - kick[i] - snare[i]) < 1e-6f, "Duplicate notes did not layer both drums");
    require(plugin.sampleMemoryBytes() == bytes, "Note assignment changed sample storage");
    const auto saved = plugin.internalSaveState();
    referenceKit(plugin);
    require(plugin.internalLoadState(saved.data(), saved.size()), "Assigned-note state failed to load");
    waitForStatus(plugin);
    plugin.reset();
    require(plugin.getInt(SalamanderKit::NoteMap) == 3 && layered == hit(plugin, 85, 127),
            "Assigned notes/layering did not survive state restoration");
    plugin.set(SalamanderKit::NoteBase, 0);
    require(plugin.displayText(SalamanderKit::NoteBase) == "C-2" && !silent(hit(plugin, 0, 127)),
            "Lowest MIDI note is not assignable");
    plugin.set(SalamanderKit::NoteBase, 127);
    require(plugin.displayText(SalamanderKit::NoteBase) == "G8" && !silent(hit(plugin, 127, 127)),
            "Highest MIDI note is not assignable");
    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    std::cout << "PASS independent note labels, full MIDI range, duplicate layering and saved assignments\n";
}

static void checkKitOptions(SalamanderKit& plugin)
{
    const auto banks = referenceBankBytes();
    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(SalamanderKit::NoteMap, 0);
    plugin.set(SalamanderKit::Selection, 3);
    plugin.set(SalamanderKit::Velocity, 0);
    plugin.reset();
    const size_t originalBytes = selectedBytes(plugin, banks);
    require(plugin.sampleMemoryBytes() == originalBytes, "Default instance loaded unselected banks");
    const auto original = render(plugin, 2048, 128, {{0, mpc::MidiEvent::noteOn(0, 36, 127)}}, true);
    plugin.set(SalamanderKit::KickSound, 1);
    plugin.reset();
    require(original == render(plugin, 2048, 128, {{0, mpc::MidiEvent::noteOn(0, 36, 127)}}, true),
            "Bank changed while transport was playing");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    require(plugin.displayText(SalamanderKit::KitStatus) == "Pending" &&
            !plugin.getBool(SalamanderKit::KitStatus) &&
            plugin.sampleMemoryBytes() == originalBytes, "Playing transport did not defer loading");
    require(silent(render(plugin, 64, 64, {{0, mpc::MidiEvent::noteOn(0, 36, 127)}})),
            "Switching did not silence old voices/new hits");
    waitForStatus(plugin);
    std::cout << "PASS stopped-only switching and loading mute\n";

    struct Choice { int parameter, option, note; const char* file; float gain; };
    const Choice choices[] = {
        {SalamanderKit::KickSound, 1, 36, "Samples/0_1_2_0.wav", -7},
        {SalamanderKit::SnareSound, 1, 37, "Samples/1_1_3_0.wav", -2},
        {SalamanderKit::SnareSound, 2, 37, "Samples/1_2_0_0.wav", -11},
        {SalamanderKit::RideSound, 1, 42, "Samples/6_1_2_0.wav", -12},
        {SalamanderKit::CrashSelect, 1, 43, "Samples/7_1_1_0.wav", -17},
        {SalamanderKit::CrashSelect, 2, 43, "Samples/7_2_0_0.wav", -17},
        {SalamanderKit::ChinaSelect, 0, 86, "Samples/8_0_0.wav", -10},
        {SalamanderKit::ChinaSelect, 1, 86, "Samples/8_1_0_0.wav", -8},
        {SalamanderKit::SplashSound, 1, 87, "Samples/8_2_1_0.wav", -15},
        {SalamanderKit::ClosedHatSound, 1, 38, "Samples/2_1_0_0.wav", -19},
        {SalamanderKit::ClosedHatSound, 2, 38, "Samples/2_2_0_0.wav", -20},
        {SalamanderKit::OpenHatSound, 1, 39, "Samples/3_1_1_0.wav", -13},
        {SalamanderKit::OpenHatSound, 2, 39, "Samples/3_2_1_0.wav", -13}
    };
    for (const auto& choice : choices)
    {
        plugin.set(choice.parameter, static_cast<float>(choice.option));
        waitForStatus(plugin);
        require(plugin.sampleMemoryBytes() == selectedBytes(plugin, banks), "Unselected samples remained resident");
        checkReferenceHit(plugin, choice.note, choice.file, choice.gain);
    }
    for (int option : {1, 2})
    {
        plugin.set(SalamanderKit::ClosedHatSound, static_cast<float>(option));
        plugin.set(SalamanderKit::OpenHatSound, static_cast<float>(option));
        waitForStatus(plugin);
        require(hit(plugin, 38, 1) == hit(plugin, 38, 127), "Selected foot hat did not cover all velocities");
        require(hit(plugin, 39, 1) == hit(plugin, 39, 63) &&
                hit(plugin, 39, 63) != hit(plugin, 39, 64) &&
                hit(plugin, 39, 64) == hit(plugin, 39, 127), "Semi-open velocity boundary is incorrect");
        checkReferenceHit(plugin, 39, option == 1 ? "Samples/3_1_0_0.wav" : "Samples/3_2_0_0.wav", -13, 63);
        plugin.set(SalamanderKit::drumParam(2, SalamanderKit::Level), 0);
        plugin.reset();
        const auto choked = render(plugin, 4096, 32, {
            {0, mpc::MidiEvent::noteOn(0, 39, 127)}, {1024, mpc::MidiEvent::noteOn(0, 38, 127)}});
        require(!silent(choked) && silent(choked, 1245), "Foot hat did not choke semi-open hat");
        plugin.set(SalamanderKit::drumParam(2, SalamanderKit::Level), 100);
        plugin.reset();
    }
    const auto stick = hit(plugin, 37, 127);
    plugin.set(SalamanderKit::NoteMap, 2);
    require(stick == hit(plugin, 74, 127), "Side-stick did not occupy the existing D4 snare pad");
    require(!silent(hit(plugin, 86, 127)) && !silent(hit(plugin, 84, 127)),
            "Accent and crash did not have separate keys");
    const auto crash = hit(plugin, 84, 127);
    plugin.set(SalamanderKit::ChinaSelect, 0);
    waitForStatus(plugin);
    require(!silent(hit(plugin, 86, 127)) && crash == hit(plugin, 84, 127) &&
            plugin.sampleMemoryBytes() == selectedBytes(plugin, banks), "First China choice disabled a component");
    plugin.set(SalamanderKit::ChinaSelect, 1);
    waitForStatus(plugin);
    plugin.set(SalamanderKit::NoteMap, 0);
    const auto saved = plugin.internalSaveState();
    const auto savedStick = hit(plugin, 37, 127);
    const auto savedCrash = hit(plugin, 43, 127);
    const auto savedAccent = hit(plugin, 86, 127);
    {
        SalamanderKit restored;
        restored.prepare(44100, 128);
        require(restored.internalLoadState(saved.data(), saved.size()), "Startup kit state failed to load");
        restored.reset();
        require(silent(render(restored, 64, 64, {{0, mpc::MidiEvent::noteOn(0, 37, 127)}}, true)),
                "Startup restore played the wrong kit before loading");
        waitForStatus(restored);
        require(savedStick == hit(restored, 37, 127) && savedCrash == hit(restored, 43, 127) &&
                savedAccent == hit(restored, 86, 127),
                "Fresh instance did not restore the selected kit");
    }
    plugin.setProgram(3);
    waitForStatus(plugin);
    require(plugin.internalLoadState(saved.data(), saved.size()), "Selected-kit state failed to load");
    waitForStatus(plugin);
    plugin.reset();
    require(savedStick == hit(plugin, 37, 127) && savedCrash == hit(plugin, 43, 127),
            "Saved bank choices did not restore their audio");

    LegacyMappingState old(plugin, 2, true);
    old.set(SalamanderKit::RootNote, 60);
    const auto previous = old.internalSaveState();
    require(plugin.internalLoadState(previous.data(), previous.size()), "1.2.0 state failed to load");
    waitForStatus(plugin);
    for (int parameter = SalamanderKit::KickSound; parameter <= SalamanderKit::CrashSound; ++parameter)
        require(plugin.getInt(parameter) == 0, "Old state retained a newly selected alternative bank");
    require(plugin.getInt(SalamanderKit::RootNote) == 60, "Old state root was overwritten");
    require(plugin.sampleMemoryBytes() == originalBytes, "Old state did not activate all components");
    require(plugin.getInt(SalamanderKit::AccentSound) == 0 && !silent(hit(plugin, 74, 127)),
            "Old original-kit state left the extra cymbal unavailable");
    require(!silent(hit(plugin, 60, 127)), "Old saved root did not play the original kick");
    std::cout << "PASS every bank/reference gain, selected-only RAM, side-stick mapping and old/new states\n";

    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    std::thread changes([&plugin] {
        for (int i = 0; i < 40; ++i)
        {
            plugin.set(SalamanderKit::SnareSound, static_cast<float>(i % 3));
            plugin.set(SalamanderKit::ChinaSelect, static_cast<float>(i % 2));
            plugin.set(SalamanderKit::OpenHatSound, static_cast<float>(i % 8));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        plugin.set(SalamanderKit::SnareSound, 2);
        plugin.set(SalamanderKit::ChinaSelect, 1);
        plugin.set(SalamanderKit::OpenHatSound, 0);
    });
    struct JoinOnExit
    {
        std::thread& thread;
        ~JoinOnExit() { if (thread.joinable()) thread.join(); }
    } joinOnExit{changes};
    for (int i = 0; i < 80; ++i)
    {
        render(plugin, 64, 64, {});
        plugin.reset();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    changes.join();
    waitForStatus(plugin);
    require(plugin.sampleMemoryBytes() == selectedBytes(plugin, banks), "Rapid edits retained a stale kit");
    plugin.set(SalamanderKit::NoteMap, 0);
    plugin.set(SalamanderKit::Selection, 3);
    plugin.set(SalamanderKit::Velocity, 0);
    checkReferenceHit(plugin, 37, "Samples/1_2_0_0.wav", -11);
    checkReferenceHit(plugin, 86, "Samples/8_1_0_0.wav", -8);
    std::cout << "PASS concurrent selector edits, resets during loading and latest-choice coalescing\n";
}

static void checkLegacyAccent(SalamanderKit& plugin)
{
    const char* files[] = {"Samples/8_0_0.wav", "Samples/8_1_0_0.wav", "Samples/8_2_1_0.wav"};
    const float gains[] = {-10, -8, -15};
    for (int mode : {0, 1, 2})
        for (int option = 3; option <= 5; ++option)
        {
            LegacyMappingState legacy(plugin, mode, true, true);
            legacy.set(SalamanderKit::RootNote, 60);
            legacy.set(SalamanderKit::CrashSound, static_cast<float>(option));
            legacy.set(SalamanderKit::LearnRoot, 1);
            const auto saved = legacy.internalSaveState();
            require(plugin.internalLoadState(saved.data(), saved.size()), "Old alternate-cymbal state failed to load");
            waitForStatus(plugin);
            const int note = mode == 0 ? 43 : mode == 1 ? 49 : 72;
            require(plugin.getInt(SalamanderKit::AccentSound) == option - 2 &&
                    plugin.getInt(SalamanderKit::noteParam(option == 5 ? SalamanderKit::SplashRole : 8)) == note &&
                    !plugin.getBool(SalamanderKit::LearnRoot), "Old accent choice/note/learn mode migrated incorrectly");
            checkReferenceHit(plugin, note, files[option - 3], gains[option - 3]);
            if (mode == 1)
                require(hit(plugin, 49, 127) == hit(plugin, 57, 127), "Old GM crash aliases were lost");
            for (int d = SalamanderKit::kLegacyDrums; d < SalamanderKit::kRoles; ++d)
                if (SalamanderKit::playableRole(d)) require(!silent(hit(plugin, plugin.getInt(SalamanderKit::noteParam(d)), 127)),
                        "An always-active extra component lost its note in a legacy mapping");
            const auto first = hit(plugin, note, 127);
            const auto migrated = plugin.internalSaveState();
            referenceKit(plugin);
            require(plugin.internalLoadState(migrated.data(), migrated.size()), "Migrated state failed to reload");
            waitForStatus(plugin);
            plugin.reset();
            require(plugin.getInt(SalamanderKit::NoteMap) == mode && first == hit(plugin, note, 127),
                    "Migrated cymbal/routing did not persist");
        }
    LegacyMappingState controls(plugin, 2, true, true);
    controls.set(SalamanderKit::CrashSound, 3);
    controls.set(SalamanderKit::drumParam(7, SalamanderKit::Pan), -35);
    controls.set(SalamanderKit::drumParam(7, SalamanderKit::Tune), 2);
    controls.set(SalamanderKit::drumParam(7, SalamanderKit::Length), 45);
    controls.set(SalamanderKit::drumParam(7, SalamanderKit::Level), 65);
    const auto saved = controls.internalSaveState();
    require(plugin.internalLoadState(saved.data(), saved.size()), "Old cymbal controls failed to load");
    waitForStatus(plugin);
    for (int p = 0; p < SalamanderKit::DrumParams; ++p)
        require(plugin.get(SalamanderKit::drumParam(8, p)) == controls.get(SalamanderKit::drumParam(7, p)),
                "Old china controls did not follow the sound to its new slot");
    plugin.set(SalamanderKit::NoteBase, 85);
    require(plugin.getInt(SalamanderKit::NoteMap) == 3 && !silent(hit(plugin, 85, 127)),
            "Editing a legacy layout did not activate individual assignments");
    const auto valid = plugin.internalSaveState();
    auto invalid = valid;
    invalid.back() = 255;
    require(plugin.internalLoadState(invalid.data(), invalid.size()), "SDK rejected valid framing of state test");
    require(plugin.displayText(SalamanderKit::KitStatus) == "STATE" &&
            !plugin.getBool(SalamanderKit::KitStatus) && silent(hit(plugin, 85, 127)),
            "Unsupported state extension did not explicitly mute");
    require(plugin.internalLoadState(valid.data(), valid.size()), "Valid state did not recover after extension error");
    waitForStatus(plugin);
    require(!silent(hit(plugin, 85, 127)), "Valid state remained muted after extension error");
    plugin.setNormalised(SalamanderKit::NoteMap, 0.81f);
    plugin.setNormalised(SalamanderKit::LearnRoot, 0.31f);
    const auto normalised = plugin.internalSaveState();
    plugin.set(SalamanderKit::NoteBase, 1);
    plugin.set(SalamanderKit::LearnRoot, 1);
    require(plugin.internalLoadState(normalised.data(), normalised.size()), "Normalised mapping state failed to load");
    require(plugin.getNormalised(SalamanderKit::NoteMap) == 0.81f &&
            plugin.getNormalised(SalamanderKit::LearnRoot) == 0.31f &&
            normalised == plugin.internalSaveState(), "New state did not preserve exact discrete parameter mappings");
    std::cout << "PASS 1.3 crash/china/splash migration, old aliases, controls and re-saved states\n";
}

static void checkCowbell(SalamanderKit& plugin)
{
    referenceKit(plugin);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(SalamanderKit::Selection, 3);
    plugin.set(SalamanderKit::Velocity, 0);
    checkReferenceHit(plugin, 88, "Samples/9_0_0.wav", -6, 39);
    checkReferenceHit(plugin, 88, "Samples/9_1_0.wav", -6, 40);
    checkReferenceHit(plugin, 88, "Samples/9_2_0.wav", -6, 80);
    plugin.set(SalamanderKit::Master, -18);
    checkReferenceHit(plugin, 88, "Samples/9_2_0.wav", -6, 127, -18);
    const auto trimmedState = plugin.internalSaveState();
    plugin.set(SalamanderKit::Master, -12);
    require(plugin.internalLoadState(trimmedState.data(), trimmedState.size()), "Saved master trim failed to load");
    waitForStatus(plugin);
    require(plugin.get(SalamanderKit::Master) == -18, "Fixed playback boost changed the saved Master control");
    checkReferenceHit(plugin, 88, "Samples/9_2_0.wav", -6, 127, -18);
    plugin.set(SalamanderKit::Master, -12);
    plugin.reset();
    require(hit(plugin, 88, 1) == hit(plugin, 88, 39) &&
            hit(plugin, 88, 39) != hit(plugin, 88, 40) &&
            hit(plugin, 88, 40) == hit(plugin, 88, 79) &&
            hit(plugin, 88, 79) != hit(plugin, 88, 80) &&
            hit(plugin, 88, 80) == hit(plugin, 88, 127), "Cowbell velocity layers are wrong");
    const auto cowbell = hit(plugin, 88, 127);
    for (size_t i = 0; i < cowbell.size(); i += 2)
        require(cowbell[i] == cowbell[i + 1], "Cowbell was not compact mono");
    const auto kick = hit(plugin, 72, 127);
    const auto bytes = plugin.sampleMemoryBytes();
    plugin.set(SalamanderKit::PercussionSound, 0);
    waitForStatus(plugin);
    require(cowbell == hit(plugin, 88, 127) && kick == hit(plugin, 72, 127) &&
            plugin.sampleMemoryBytes() == bytes, "Legacy Cowbell Off disabled playback or released PCM");
    plugin.set(SalamanderKit::PercussionSound, 1);
    waitForStatus(plugin);
    Version14State old(plugin);
    old.set(SalamanderKit::NoteBase, 88);
    const auto oldState = old.internalSaveState();
    require(plugin.internalLoadState(oldState.data(), oldState.size()), "1.4 state failed to load");
    waitForStatus(plugin);
    plugin.reset();
    require(plugin.getInt(SalamanderKit::PercussionSound) == 0 &&
            plugin.getInt(SalamanderKit::PercussionNote) != 88 &&
            plugin.sampleMemoryBytes() == bytes &&
            kick == hit(plugin, 88, 127), "1.4 migration added a cowbell to an existing note");
    plugin.set(SalamanderKit::PercussionSound, 1);
    waitForStatus(plugin);
    neutralVariation(plugin);
    plugin.set(SalamanderKit::PercussionNote, 85);
    plugin.reset();
    require(cowbell == hit(plugin, 85, 127), "Cowbell note assignment did not move only the cowbell");
    plugin.set(SalamanderKit::PercussionNote, 88);
    plugin.reset();
    const auto stacked = hit(plugin, 88, 127);
    for (size_t i = 0; i < stacked.size(); ++i)
        require(std::fabs(stacked[i] - kick[i] - cowbell[i]) < 1e-6f, "Cowbell did not layer with another slot");
    const auto saved = plugin.internalSaveState();
    referenceKit(plugin);
    require(plugin.internalLoadState(saved.data(), saved.size()), "Saved cowbell state failed to load");
    waitForStatus(plugin);
    plugin.reset();
    require(stacked == hit(plugin, 88, 127), "Cowbell routing did not survive saving");
    std::cout << "PASS always-active cowbell layers/gain/mono, independent/layered notes and 1.4/new state migration\n";
}

static void checkDiscreteSteps(SalamanderKit& plugin)
{
    AEffect effect{};
    effect.object = &plugin;
    for (int index : std::array<int, 14>{{SalamanderKit::KickSound, SalamanderKit::SnareSound, SalamanderKit::RideSound,
                     SalamanderKit::CrashSelect, SalamanderKit::ChinaSelect, SalamanderKit::ClosedHatSound,
                     SalamanderKit::OpenHatSound, SalamanderKit::PercussionSound, SalamanderKit::NoteBase,
                     SalamanderKit::PercussionNote, SalamanderKit::SplashSound, SalamanderKit::SemiSound,
                     SalamanderKit::StickNote, SalamanderKit::SplashNote}})
    {
        VstParameterProperties properties{};
        require(mpc::detail::dispatcher(&effect, effGetParameterProperties, index, 0, &properties, 0) == 1,
                "Host did not receive discrete parameter metadata");
        require((properties.flags & kVstParameterUsesFloatStep) && properties.stepInteger == 1 &&
                properties.stepFloat == 1.0f / (plugin.param(index).max - plugin.param(index).min) &&
                properties.smallStepFloat == properties.stepFloat &&
                properties.largeStepFloat == properties.stepFloat, "Q-Link metadata does not step one choice/note");
    }
    VstParameterProperties continuous{};
    require(mpc::detail::dispatcher(&effect, effGetParameterProperties, SalamanderKit::Master, 0, &continuous, 0) == 1 &&
            !(continuous.flags & kVstParameterUsesFloatStep), "Continuous level control gained discrete steps");
    std::cout << "PASS normalized host step sizes for instrument choices and notes\n";
}

static void put16(std::vector<uint8_t>& bytes, size_t position, uint32_t value)
{
    bytes[position] = static_cast<uint8_t>(value);
    bytes[position + 1] = static_cast<uint8_t>(value >> 8);
}

static void put32(std::vector<uint8_t>& bytes, size_t position, uint32_t value)
{
    put16(bytes, position, value);
    put16(bytes, position + 2, value >> 16);
}

static std::vector<uint8_t> pcmWave(int channels, const std::vector<int16_t>& values)
{
    std::vector<uint8_t> bytes(44 + values.size() * 2, 0);
    std::memcpy(bytes.data(), "RIFF", 4);
    put32(bytes, 4, static_cast<uint32_t>(bytes.size() - 8));
    std::memcpy(bytes.data() + 8, "WAVEfmt ", 8);
    put32(bytes, 16, 16);
    put16(bytes, 20, 1); put16(bytes, 22, static_cast<uint32_t>(channels));
    put32(bytes, 24, 48000); put32(bytes, 28, 48000 * channels * 2);
    put16(bytes, 32, static_cast<uint32_t>(channels * 2)); put16(bytes, 34, 16);
    std::memcpy(bytes.data() + 36, "data", 4);
    put32(bytes, 40, static_cast<uint32_t>(values.size() * 2));
    for (size_t i = 0; i < values.size(); ++i)
        put16(bytes, 44 + i * 2, static_cast<uint16_t>(values[i]));
    return bytes;
}

static void checkPcmLoader()
{
    for (int channels : {1, 2})
    {
        auto bytes = pcmWave(channels, {-32768, 32767, -12345, 12345, -1, 0, 1, -234});
        PcmSample compact;
        dsp::WavData reference;
        require(compact.parse(bytes) && dsp::parseWav(bytes, reference), "PCM fixture did not load");
        for (size_t frame = 0; frame < reference.numFrames(); ++frame)
            for (int c = 0; c < 2; ++c)
                require(compact.read(frame, c) == reference.channels[channels == 1 ? 0 : c][frame],
                        "Signed PCM conversion/channel addressing changed audio");

        // Unknown odd-sized chunks must include their padding and not shift PCM data.
        bytes.insert(bytes.begin() + 12, {'J', 'U', 'N', 'K', 1, 0, 0, 0, 99, 0});
        put32(bytes, 4, static_cast<uint32_t>(bytes.size() - 8));
        require(compact.parse(bytes) && compact.read(0, 0) == -1, "Padded metadata corrupted PCM");
    }
    const auto valid = pcmWave(2, {-32768, 32767, 0, 1});
    PcmSample sample;
    auto damaged = valid;
    damaged.pop_back();
    require(!sample.parse(damaged), "Truncated RIFF was accepted");
    damaged = valid; put32(damaged, 40, 0xFFFFFFFFu);
    require(!sample.parse(damaged), "Oversized data chunk was accepted");
    damaged = valid; put16(damaged, 34, 24);
    require(!sample.parse(damaged), "Non-16-bit samples were accepted");
    damaged = valid; put16(damaged, 20, 3);
    require(!sample.parse(damaged), "Float format was accepted as PCM16");
    damaged = valid; put16(damaged, 32, 0);
    require(!sample.parse(damaged), "Invalid frame alignment was accepted");
    damaged = valid; put16(damaged, 22, 3);
    require(!sample.parse(damaged), "Unsupported channel count was accepted");
    require(!sample.parse(pcmWave(2, {0, 1, 2})), "Partial stereo frame was accepted");
    std::cout << "PASS PCM16 conversion, mono duplication and malformed WAV rejection\n";
}

int main(int argc, char** argv)
{
    try
    {
        checkPcmLoader();
        if (argc > 1 && std::strcmp(argv[1], "--pcm-only") == 0) return 0;
        SalamanderKit plugin;
        plugin.prepare(44100, 512);
        plugin.reset();
        require(plugin.getInt(SalamanderKit::NoteMap) == 3, "New default must use assigned notes");
        plugin.set(SalamanderKit::NoteMap, 0);
        if (argc > 1 && (std::strcmp(argv[1], "--reload-missing") == 0 ||
                        std::strcmp(argv[1], "--reload-extra-missing") == 0))
        {
            const bool extra = std::strcmp(argv[1], "--reload-extra-missing") == 0;
            const int parameter = extra ? SalamanderKit::SemiSound : SalamanderKit::SnareSound;
            plugin.set(parameter, extra ? 2 : 1);
            waitForStatus(plugin, "MISSING");
            require(plugin.sampleMemoryBytes() == 0 && silent(hit(plugin, 36, 127)),
                    "Failed switch retained samples or substituted audio");
            plugin.set(parameter, 0);
            waitForStatus(plugin);
            require(!silent(hit(plugin, 36, 127)), "Selecting a valid bank did not recover after failure");
            std::cout << "PASS failed bank loading releases memory, surfaces error and recovers\n";
            return 0;
        }
        if (argc > 1)
        {
            require(plugin.displayText(SalamanderKit::KitStatus) == "MISSING", "Missing kit must be visible");
            require(silent(hit(plugin, 36, 127)), "Missing kit must not substitute another sound");
            std::cout << "PASS missing/invalid-content error and mute\n";
            return 0;
        }
        require(plugin.displayText(SalamanderKit::KitStatus) == "Ready", "Prepared kit not ready");

        std::vector<std::array<int, 13>> presetBanks;
        const int requestedNotes[] = {72,79,86,89,83,84,93,98,96,77,81,88,-1,95};
        const char* requestedLabels[] = {"C4","G4","D5","F5","B4","C5","A5","D6","C6","F4","A4","E5","","B5"};
        std::vector<std::array<float, 20>> profiles;
        for (int preset = 0; preset < plugin.numPrograms(); ++preset)
        {
            plugin.setProgram(preset);
            waitForStatus(plugin);
            plugin.reset();
            for (int d = 0; d < SalamanderKit::kRoles; ++d)
            {
                if (!SalamanderKit::playableRole(d)) continue;
                require(plugin.getInt(SalamanderKit::noteParam(d)) == requestedNotes[d] &&
                        plugin.displayText(SalamanderKit::noteParam(d)) == requestedLabels[d],
                        "Factory preset did not use the corrected thirteen-key mapping");
                require(!silent(hit(plugin, requestedNotes[d], 100)), "Factory preset component was not playable");
            }
            require(silent(hit(plugin, 60, 100)), "Factory preset still triggered at C3");
            for (int d = 0; d < SalamanderKit::kDrums; ++d)
                require(std::fabs(plugin.get(SalamanderKit::drumParam(d, SalamanderKit::Pan)) -
                                  SalamanderKit::kPans[d]) < 1e-4f,
                        "Factory preset stereo spread is incorrect");
            require(plugin.get(SalamanderKit::LevelRandom) > 0 && plugin.get(SalamanderKit::PitchRandom) > 0 &&
                    plugin.get(SalamanderKit::DelayRandom) > 0, "A factory preset still has no added variation");
            const std::array<int, 13> choices{{plugin.getInt(SalamanderKit::KickSound), plugin.getInt(SalamanderKit::SnareSound),
                plugin.getInt(SalamanderKit::ClosedHatSound), plugin.getInt(SalamanderKit::OpenHatSound),
                plugin.getInt(SalamanderKit::RideSound), plugin.getInt(SalamanderKit::CrashSelect),
                plugin.getInt(SalamanderKit::ChinaSelect), plugin.getInt(SalamanderKit::PercussionSound),
                plugin.getInt(SalamanderKit::StickSound), plugin.getInt(SalamanderKit::PedalSound),
                plugin.getInt(SalamanderKit::SemiSound), plugin.getInt(SalamanderKit::SplashSound),
                plugin.getInt(SalamanderKit::OpeningSound)}};
            require(std::find(presetBanks.begin(), presetBanks.end(), choices) == presetBanks.end(),
                    "Factory presets have duplicate instrument combinations");
            presetBanks.push_back(choices);
            std::array<float, 20> profile{};
            for (int g = 0; g < SalamanderKit::kGroups; ++g)
                for (int p = 0; p < SalamanderKit::GroupParams; ++p)
                    profile[g * SalamanderKit::GroupParams + p] = plugin.get(SalamanderKit::groupParam(g, p));
            require(std::find(profiles.begin(), profiles.end(), profile) == profiles.end(),
                    "Factory presets did not have distinct humanization profiles");
            profiles.push_back(profile);
            require(plugin.getBool(SalamanderKit::ProtectStrong) && !plugin.getBool(SalamanderKit::Repeat) &&
                    plugin.get(SalamanderKit::groupParam(0, SalamanderKit::GroupLate)) == 0 &&
                    plugin.get(SalamanderKit::groupParam(0, SalamanderKit::GroupDrop)) == 0 &&
                    plugin.get(SalamanderKit::groupParam(1, SalamanderKit::GroupDrop)) > 0 &&
                    plugin.get(SalamanderKit::groupParam(2, SalamanderKit::GroupDrop)) > 0,
                    "Factory preset did not humanize conservatively with a protected steady kick");
            require(plugin.get(SalamanderKit::SemiChance) > 0 &&
                    plugin.getInt(SalamanderKit::OpenHatSound) != plugin.getInt(SalamanderKit::OpeningSound) + 1,
                    "Factory preset's automatic hat articulation was ineffective");
        }
        checkAssignedNotes(plugin);
        referenceKit(plugin);
        waitForStatus(plugin);
        neutralVariation(plugin);
        plugin.set(SalamanderKit::NoteMap, 0);
        plugin.reset();
        std::cout << "PASS C4 factory preset roots\n";

        std::vector<std::vector<float>> previous;
        for (int bag = 0; bag < 3; ++bag)
        {
            std::vector<std::vector<float>> current;
            for (int i = 0; i < 8; ++i)
            {
                auto audio = hit(plugin, 38, 100);
                require(!silent(audio), "Closed hat is silent");
                for (const auto& earlier : current) require(audio != earlier, "Shuffle repeated inside a bag");
                if (i == 0 && !previous.empty())
                    require(audio != previous.back(), "Shuffle repeated across bag boundary");
                current.push_back(std::move(audio));
            }
            previous = current;
        }
        std::cout << "PASS shuffled pools and boundary repeat avoidance\n";

        plugin.set(SalamanderKit::Selection, 1);
        plugin.reset();
        std::vector<std::vector<float>> cycle;
        for (int i = 0; i < 16; ++i)
        {
            auto audio = hit(plugin, 38, 100);
            if (i < 8) cycle.push_back(audio);
            else require(audio == cycle[i - 8], "Cycle did not repeat in order");
        }
        plugin.set(SalamanderKit::Selection, 2);
        plugin.reset();
        auto last = hit(plugin, 38, 100);
        for (int i = 0; i < 64; ++i)
        {
            auto audio = hit(plugin, 38, 100);
            require(audio != last, "Random immediately repeated a recording");
            last = std::move(audio);
        }
        std::cout << "PASS cycle and random modes\n";

        plugin.set(SalamanderKit::Selection, 3);
        plugin.set(SalamanderKit::Velocity, 0);
        plugin.reset();
        require(hit(plugin, 37, 1) == hit(plugin, 37, 29), "Ghost layer boundary incorrect");
        require(hit(plugin, 37, 29) != hit(plugin, 37, 30), "Missing ghost-to-soft transition");
        require(hit(plugin, 37, 30) == hit(plugin, 37, 59), "Soft layer boundary incorrect");
        require(hit(plugin, 37, 59) != hit(plugin, 37, 60), "Missing soft-to-medium transition");
        require(hit(plugin, 37, 60) == hit(plugin, 37, 100), "Medium layer boundary incorrect");
        require(hit(plugin, 37, 100) != hit(plugin, 37, 101), "Missing medium-to-loud transition");
        require(hit(plugin, 37, 101) == hit(plugin, 37, 127), "Loud layer boundary incorrect");
        require(hit(plugin, 39, 50) != hit(plugin, 39, 51), "Missing open-hat soft transition");
        require(hit(plugin, 39, 89) != hit(plugin, 39, 90), "Missing open-hat loud transition");
        std::cout << "PASS fixed mode and velocity layer edges\n";

        // Check playback rate and exact event offset against an independently loaded WAV.
        dsp::WavData sample;
        require(dsp::loadWav(mpc::contentPath("Samples/0_2_0.wav"), sample), "Cannot read reference kick");
        plugin.reset();
        const auto kick = render(plugin, 2048, 32, {{37, mpc::MidiEvent::noteOn(0, 36, 127)}});
        for (int i = 0; i < 37 * 2; ++i) require(kick[i] == 0, "MIDI event played early");
        for (int i = 0; i < 1900; ++i)
        {
            const double position = i * 48000.0 / 44100;
            const size_t index = static_cast<size_t>(position);
            const float fraction = static_cast<float>(position - index);
            for (int c = 0; c < 2; ++c)
            {
                const auto& channel = sample.channels[sample.numChannels() == 1 ? 0 : c];
                const float expected = (channel[index] +
                    fraction * (channel[index + 1] - channel[index])) *
                    dbToGain(-7) * dbToGain(-9);
                require(std::fabs(kick[(i + 37) * 2 + c] - expected) < 1e-6f, "Playback rate/offset incorrect");
            }
        }
        require(sample.numChannels() == 1, "Prepared kick did not become mono");
        for (size_t i = 0; i < kick.size(); i += 2)
            require(kick[i] == kick[i + 1], "Centered mono kick did not feed both outputs equally");
        require(dsp::loadWav(mpc::contentPath("Samples/2_1_0.wav"), sample) &&
                sample.numChannels() == 2, "Closed hat did not retain stereo");
        plugin.reset();
        const auto hat = render(plugin, 2048, 32, {{37, mpc::MidiEvent::noteOn(0, 38, 127)}});
        bool stereoDifference = false;
        for (int i = 0; i < 1900; ++i)
        {
            const double position = i * 48000.0 / 44100;
            const size_t index = static_cast<size_t>(position);
            const float fraction = static_cast<float>(position - index);
            for (int c = 0; c < 2; ++c)
            {
                const auto& channel = sample.channels[c];
                const float expected = (channel[index] + fraction * (channel[index + 1] - channel[index])) *
                    dbToGain(-15) * dbToGain(-9);
                require(std::fabs(hat[(i + 37) * 2 + c] - expected) < 1e-6f, "Stereo PCM interpolation changed audio");
            }
            stereoDifference = stereoDifference || hat[(i + 37) * 2] != hat[(i + 37) * 2 + 1];
        }
        require(stereoDifference, "Stereo hat collapsed to mono");
        for (int pan : {-100, 100})
        {
            plugin.set(SalamanderKit::drumParam(0, SalamanderKit::Pan), static_cast<float>(pan));
            plugin.reset();
            const auto panned = hit(plugin, 36, 127);
            const int muted = pan > 0 ? 0 : 1;
            require(!silent(panned), "Panning muted both mono outputs");
            for (size_t i = muted; i < panned.size(); i += 2)
                require(panned[i] == 0, "Mono pan did not mute the opposite output");
        }
        for (const auto& item : std::array<std::pair<int, const char*>, 3>{{{-25, "25L"}, {10, "10R"}, {0, "C"}}})
        {
            plugin.set(SalamanderKit::drumParam(0, SalamanderKit::Pan), static_cast<float>(item.first));
            require(plugin.displayText(SalamanderKit::drumParam(0, SalamanderKit::Pan)) == item.second,
                    "Pan labels do not use the MPC L/R convention");
        }
        plugin.set(SalamanderKit::drumParam(0, SalamanderKit::Pan), 0);
        plugin.reset();
        require(!silent(kick), "Kick did not trigger");
        require(silent(hit(plugin, 60, 127)), "Unsupported note unexpectedly sounded");
        auto snarePads = hit(plugin, 37, 100);
        plugin.set(SalamanderKit::NoteMap, 1);
        plugin.reset();
        require(snarePads == hit(plugin, 38, 100), "GM snare mapping incorrect");
        plugin.set(SalamanderKit::NoteMap, 0);
        std::cout << "PASS rate conversion, MIDI offset and note maps\n";

        std::vector<std::vector<float>> reference;
        plugin.set(SalamanderKit::ChinaSelect, 0);
        plugin.set(SalamanderKit::PercussionSound, 0);
        waitForStatus(plugin);
        for (int drum = 0; drum < 8; ++drum)
        {
            reference.push_back(hit(plugin, 36 + drum, 100));
            require(!silent(reference.back()), "Reference drum is silent");
        }
        plugin.set(SalamanderKit::NoteMap, 2);
        const int degrees[] = {0, 2, 4, 5, 7, 9, 11, 12};
        plugin.reset();
        for (int drum = 0; drum < 8; ++drum)
            require(reference[drum] == hit(plugin, 72 + degrees[drum], 100),
                    "Default C4 pads mapped to the wrong drums");
        plugin.set(SalamanderKit::RootNote, 60);
        const auto oldRootState = plugin.internalSaveState();
        referenceKit(plugin);
        require(plugin.internalLoadState(oldRootState.data(), oldRootState.size()), "Older root state failed to load");
        waitForStatus(plugin);
        plugin.reset();
        require(reference[0] == hit(plugin, 60, 100), "Saved C3 root was overwritten by new C4 default");
        for (int root : {60, 72})
        {
            plugin.set(SalamanderKit::RootNote, static_cast<float>(root));
            plugin.reset();
            for (int drum = 0; drum < 8; ++drum)
                require(reference[drum] == hit(plugin, root + degrees[drum], 100),
                        "C-major pad triggered the wrong drum");
            for (int offset : {1, 3, 6, 8, 10, 14, 16, 17, 19, 21, 23, 24, 26})
            {
                bool assigned = false;
                for (int d = 8; d < SalamanderKit::kRoles; ++d)
                    assigned |= SalamanderKit::playableRole(d) && plugin.getInt(SalamanderKit::noteParam(d)) == root + offset;
                require(silent(hit(plugin, root + offset, 100)) != assigned,
                        "Legacy mapping lost active extra notes or sounded an unassigned note");
            }
        }
        for (int mode : {0, 1})
        {
            LegacyMappingState legacy(plugin, mode);
            const auto state = legacy.internalSaveState();
            require(plugin.internalLoadState(state.data(), state.size()), "Legacy state load failed");
            waitForStatus(plugin);
            plugin.reset();
            require(plugin.getInt(SalamanderKit::NoteMap) == mode, "Legacy mode changed after adding a choice");
            require(reference[1] == hit(plugin, mode == 0 ? 37 : 38, 100), "Legacy drum mapping changed");
        }
        std::cout << "PASS saved C-major roots, legacy pad/GM modes and silent old upper pads\n";
        plugin.set(SalamanderKit::NoteMap, 0);
        plugin.set(SalamanderKit::Selection, 3);
        plugin.set(SalamanderKit::Velocity, 0);

        plugin.reset();
        auto oneShot = render(plugin, 4096, 128, {{0, mpc::MidiEvent::noteOn(0, 37, 100)}});
        plugin.reset();
        require(oneShot == render(plugin, 4096, 128, {
            {0, mpc::MidiEvent::noteOn(0, 37, 100)}, {80, mpc::MidiEvent::noteOff(0, 37)}}),
            "Note-off interrupted a drum one-shot");
        plugin.reset();
        auto overlapping = render(plugin, 4096, 128, {
            {0, mpc::MidiEvent::noteOn(0, 37, 100)}, {256, mpc::MidiEvent::noteOn(0, 37, 100)}});
        plugin.reset();
        auto second = render(plugin, 4096, 128, {{256, mpc::MidiEvent::noteOn(0, 37, 100)}});
        for (size_t i = 0; i < overlapping.size(); ++i)
            require(std::fabs(overlapping[i] - oneShot[i] - second[i]) < 1e-6f, "Retrigger cut off an older drum");

        plugin.set(SalamanderKit::drumParam(2, SalamanderKit::Level), 0);
        plugin.reset();
        auto choked = render(plugin, 4096, 32, {
            {0, mpc::MidiEvent::noteOn(0, 39, 127)}, {1024, mpc::MidiEvent::noteOn(0, 38, 127)}});
        require(!silent(choked), "Open hat was silent");
        require(silent(choked, 1024 + 221), "Closed hat did not fade open hat");
        plugin.reset();
        auto newer = render(plugin, 4096, 128, {
            {0, mpc::MidiEvent::noteOn(0, 38, 127)}, {256, mpc::MidiEvent::noteOn(0, 39, 127)}});
        require(!silent(newer, 512), "Older closed hat incorrectly choked newer open hat");
        plugin.set(SalamanderKit::drumParam(2, SalamanderKit::Level), 100);
        std::cout << "PASS overlapping one-shots and hat choking\n";

        plugin.set(SalamanderKit::Selection, 0);
        plugin.set(SalamanderKit::DelayRandom, 10);
        plugin.set(SalamanderKit::PitchRandom, 15);
        plugin.set(SalamanderKit::LevelRandom, 3);
        plugin.reset();
        std::vector<Event> pattern;
        for (int i = 0; i < 24; ++i)
            pattern.push_back({i * 701 + 19, mpc::MidiEvent::noteOn(0, 36 + i % 8, 45 + i % 80)});
        auto small = render(plugin, 18000, 32, pattern, true);
        plugin.reset();
        require(small == render(plugin, 18000, 512, pattern, true), "Block size altered deterministic playback");
        stop(plugin);
        require(small == render(plugin, 18000, 128, pattern, true), "Transport restart did not reproduce playback");
        plugin.reset();
        auto beforeLoad = render(plugin, 18000, 128, pattern, true);
        const auto state = plugin.internalSaveState();
        plugin.set(SalamanderKit::Seed, 99);
        require(plugin.internalLoadState(state.data(), state.size()), "State load failed");
        plugin.reset();
        require(beforeLoad == render(plugin, 18000, 128, pattern, true), "State did not preserve seeded settings");
        for (int controller : {120, 123})
        {
            plugin.reset();
            auto stopped = render(plugin, 4096, 32, {
                {0, mpc::MidiEvent::noteOn(0, 39, 127)}, {1, mpc::MidiEvent::cc(0, controller, 0)}});
            require(silent(stopped, 1), "All-notes-off left a delayed/sounding hit");
        }
        std::cout << "PASS seeded replay, block sizes, state and cancellation\n";
        checkKitOptions(plugin);
        checkLegacyAccent(plugin);
        checkCowbell(plugin);
        checkDiscreteSteps(plugin);
        checkHumanization(plugin);
        checkExpandedSounds(plugin);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
