// MIDI -> velocity layer -> shuffled recording -> overlapping one-shot voices.
// SPDX-License-Identifier: MIT

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/noise.h"
#include "dsp/smoother.h"

#include <array>
#include <chrono>
#include <new>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>

using mpc::dsp::dbToGain;

namespace {

struct PcmSample
{
    std::vector<int16_t> pcm;
    double sampleRate = 0;
    int channels = 0;

    size_t numFrames() const { return channels == 0 ? 0 : pcm.size() / channels; }

    float read(size_t frame, int channel) const
    {
        return static_cast<float>(pcm[frame * channels + (channels == 1 ? 0 : channel)]) *
            (1.0f / 32768.0f);
    }

    bool parse(const std::vector<uint8_t>& bytes)
    {
        pcm.clear();
        channels = 0; sampleRate = 0;
        if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
            std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) return false;
        auto u16 = [&](size_t p) { return static_cast<uint32_t>(bytes[p]) |
            (static_cast<uint32_t>(bytes[p + 1]) << 8); };
        auto u32 = [&](size_t p) { return u16(p) | (u16(p + 2) << 16); };
        const uint32_t riffSize = u32(4);
        if (riffSize < 4 || riffSize > bytes.size() - 8) return false;
        const size_t limit = static_cast<size_t>(riffSize) + 8;
        size_t position = 12, dataPosition = 0, dataLength = 0;
        uint32_t rate = 0, channelCount = 0;
        bool foundFormat = false, foundData = false;
        while (position < limit)
        {
            if (limit - position < 8) return false;
            const uint32_t length = u32(position + 4);
            const size_t body = position + 8;
            if (length > limit - body) return false;
            const size_t padding = length & 1u;
            if (padding > limit - body - length) return false;
            if (std::memcmp(bytes.data() + position, "fmt ", 4) == 0)
            {
                if (foundFormat || length < 16) return false;
                channelCount = u16(body + 2);
                rate = u32(body + 4);
                const uint32_t alignment = u16(body + 12);
                if (u16(body) != 1 || u16(body + 14) != 16 ||
                    (channelCount != 1 && channelCount != 2) ||
                    rate < 8000 || rate > 192000 || alignment != channelCount * 2 ||
                    u32(body + 8) != rate * alignment) return false;
                foundFormat = true;
            }
            else if (std::memcmp(bytes.data() + position, "data", 4) == 0)
            {
                if (foundData) return false;
                dataPosition = body; dataLength = length;
                foundData = true;
            }
            position = body + length + padding;
        }
        if (!foundFormat || !foundData || dataLength % (channelCount * 2) != 0 ||
            dataLength / (channelCount * 2) < 2) return false;
        pcm.resize(dataLength / 2);
        for (size_t i = 0; i < pcm.size(); ++i)
        {
            const int value = static_cast<int>(u16(dataPosition + i * 2));
            pcm[i] = static_cast<int16_t>(value < 32768 ? value : value - 65536);
        }
        channels = static_cast<int>(channelCount);
        sampleRate = rate;
        return true;
    }
};

} // namespace

class SalamanderKit : public mpc::Plugin
{
public:
    static constexpr int kLegacyDrums = 8, kDrums = 10, kRoles = 15, kGroups = 4,
                         kMaxBanks = 8, kLayers = 4, kHits = 8, kVoices = 48, SplashRole = 13,
                         OpeningRole = 14;
    static constexpr int kDefaultRoot = 72;
    enum Global { Master, Selection, Velocity, LevelRandom, PitchRandom, DelayRandom,
                  NoteMap, Seed, Repeat, KitStatus, Globals };
    enum DrumParam { Level, Tune, Length, Pan, DrumParams };
    enum Mapping { RootNote = Globals + kLegacyDrums * DrumParams, LearnRoot };
    enum Sounds { KickSound = LearnRoot + 1, SnareSound, RideSound, CrashSound };
    enum Added { CrashSelect = CrashSound + 1, AccentSound, ClosedHatSound, OpenHatSound,
                 AccentControls, NoteBase = AccentControls + DrumParams,
                 LegacyCrashRole = NoteBase + 9, PercussionSound,
                 PercussionControls, PercussionNote = PercussionControls + DrumParams };
    enum Human { StickSound = PercussionNote + 1, LegacyPedalSound, LegacySemiSound,
                 StickNote, PedalNote, SemiNote, StickLevel, PedalLevel, SemiLevel,
                 StickChance, PedalChance, SemiChance, ProtectStrong, GroupBase };
    enum GroupParam { GroupLevel, GroupPitch, GroupLate, GroupVelocity, GroupDrop, GroupParams };
    enum Expanded { LegacyChinaSelect = GroupBase + kGroups * GroupParams, SplashSound,
                    SplashControls, SplashNote = SplashControls + DrumParams };
    enum AlwaysActive { ChinaSelect = SplashNote + 1, PedalSound, SemiSound };
    enum Transitions { OpeningSound = SemiSound + 1, HatWindow };
    static constexpr std::array<int, kDrums> kBankCounts{{2, 3, 3, 8, 1, 1, 2, 3, 3, 1}};
    static constexpr std::array<int, kDrums> kNotes{{72, 79, 86, 89, 83, 84, 93, 98, 96, 77}};
    static constexpr std::array<int, 3> kExtraNotes{{81, 88, 89}};
    static constexpr std::array<int, kLegacyDrums> kScaleOffsets{{0, 2, 4, 5, 7, 9, 11, 12}};
    static constexpr std::array<int, kDrums> kPans{{0, -10, -30, -30, 35, -25, 40, -45, 45, -35}};
    static int parentDrum(int role)
    { return role < kDrums || role == SplashRole ? role : role == 10 ? 1 : role == 11 ? 2 : 3; }
    static int bankOrigin(int role) { return role == SplashRole ? 8 : parentDrum(role); }
    static bool independentControls(int role) { return role < kDrums || role == SplashRole; }
    static bool playableRole(int role) { return role >= 0 && role < kRoles && role != 12 && role != OpeningRole; }
    static int groupFor(int role)
    { const int d = parentDrum(role); return d == 0 ? 0 : d == 1 ? 1 : d == 2 || d == 3 ? 2 : 3; }
    static int groupParam(int group, int parameter) { return GroupBase + group * GroupParams + parameter; }
    static int drumParam(int drum, int parameter)
    {
        if (drum == SplashRole) return SplashControls + parameter;
        if (drum == OpeningRole && parameter == Level) return SemiLevel;
        if (drum >= kDrums)
            return parameter == Level ? StickLevel + drum - kDrums : drumParam(parentDrum(drum), parameter);
        return (drum == 9 ? PercussionControls : drum == 8 ? AccentControls : Globals + drum * DrumParams) + parameter;
    }
    static int noteParam(int drum)
    { return drum == OpeningRole ? SemiNote : drum == SplashRole ? SplashNote : drum >= kDrums ? StickNote + drum - kDrums :
             drum == 9 ? PercussionNote : NoteBase + drum; }
    static bool isNoteParam(int index)
    { return (index >= NoteBase && index < NoteBase + 9) || index == PercussionNote ||
             (index >= StickNote && index <= SemiNote) || index == SplashNote; }

    static int variedVelocity(int velocity, float percent, mpc::dsp::Xorshift32& random)
    {
        const float width = std::min(velocity * percent * 0.01f,
                                    static_cast<float>(std::min(velocity - 1, 127 - velocity)));
        if (width <= 0) return velocity;
        const float first = random.nextFloat(), second = random.nextFloat();
        const float offset = (first - second) * width;
        return mpc::clamp(static_cast<int>(std::lround(velocity + offset)), 1, 127);
    }

    static float protection(int velocity, bool enabled)
    { return enabled ? mpc::clamp((96 - velocity) / 64.0f, 0.0f, 1.0f) : 1.0f; }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "Salamander Kit";
        info.vendor = "jsmith13";
        info.uniqueId = MPC_FOURCC('J', 'v', 'l', 'Y');
        info.version = 1000;
        info.isInstrument = true;
        info.numInputs = 0;
        info.numOutputs = 2;
        return info;
    }

    SalamanderKit() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam("master", "Master", -48, 0, -12, "dB", 1));
        addParam(choiceParam("selection", "Selection", {"Shuffle", "Cycle", "Random", "Fixed"}));
        addParam(floatParam("velocity", "Vel Response", 0, 100, 100, "%", 0));
        addParam(floatParam("level_random", "Level Random", 0, 3, 0.25f, "dB", 2));
        addParam(floatParam("pitch_random", "Pitch Random", 0, 15, 1.5f, "ct", 1));
        addParam(floatParam("delay_random", "Late Random", 0, 10, 0.5f, "ms", 1));
        addParam(choiceParam("note_map", "Note Map", {"Pads", "GM", "C Major", "Assigned"}, 3));
        addParam(intParam("seed", "Seed", 1, 65535, 1234));
        addParam(choiceParam("repeat", "Variation", {"Evolve", "Repeat"}, 0));
        auto status = boolParam("kit_status", "Kit Ready", false);
        status.automatable = false;
        addParam(status);
        const char* names[] = {"Kick", "Snare", "CHat", "OHat", "LTom", "HTom", "Ride", "Crash", "China"};
        const char* ids[] = {"kick", "snare", "chat", "ohat", "ltom", "htom", "ride", "crash", "accent"};
        for (int d = 0; d < kLegacyDrums; ++d)
        {
            const std::string id(ids[d]), name(names[d]);
            addParam(floatParam((id + "_level").c_str(), (name + " Level").c_str(), 0, 100, 100, "%", 0));
            addParam(floatParam((id + "_tune").c_str(), (name + " Tune").c_str(), -6, 6, 0, "st", 1));
            addParam(floatParam((id + "_length").c_str(), (name + " Length").c_str(), 10, 100, 100, "%", 0));
            addParam(floatParam((id + "_pan").c_str(), (name + " Pan").c_str(), -100, 100, kPans[d], "%", 0));
        }
        auto root = intParam("root_note", "Root MIDI", 0, 115, kDefaultRoot);
        root.automatable = false;
        addParam(root);
        auto learn = boolParam("learn_root", "Learn Root", false);
        learn.automatable = false;
        addParam(learn);
        const char* soundIds[] = {"kick_sound", "snare_sound", "ride_sound", "crash_sound"};
        const char* soundNames[] = {"Kick Sound", "Snare Sound", "Ride Sound", "Legacy Crash"};
        const std::vector<std::string> choices[] = {
            {"Kick 1", "Kick 2"}, {"Snare 1", "Snare 2", "Side-stick"},
            {"Ride 1", "Ride 2"}, {"Crash 1", "Crash 2", "Crash 3", "China 1", "China 2", "Splash"}
        };
        for (int i = 0; i < 4; ++i)
        {
            auto sound = choiceParam(soundIds[i], soundNames[i], choices[i]);
            sound.automatable = false;
            addParam(sound);
        }
        const char* addedIds[] = {"crash_select", "accent_sound", "closed_hat_sound", "open_hat_sound"};
        const char* addedNames[] = {"Crash Sound", "Legacy Accent", "Closed Hat Sound", "Open Hat Sound"};
        const std::vector<std::string> addedChoices[] = {
            {"Crash 1", "Crash 2", "Crash 3"}, {"Off", "China 1", "China 2", "Splash"},
            {"Closed", "Foot-close", "Foot-stomp"},
            {"Open", "Semi 2", "Semi 5", "Semi 1", "Semi 3", "Semi 4", "Semi 6", "Semi 7"}
        };
        for (int i = 0; i < 4; ++i)
        {
            auto sound = choiceParam(addedIds[i], addedNames[i], addedChoices[i], i == 1 ? 1 : 0);
            sound.automatable = false;
            addParam(sound);
        }
        addParam(floatParam("accent_level", "China Level", 0, 100, 100, "%", 0));
        addParam(floatParam("accent_tune", "China Tune", -6, 6, 0, "st", 1));
        addParam(floatParam("accent_length", "China Length", 10, 100, 100, "%", 0));
        addParam(floatParam("accent_pan", "China Pan", -100, 100, kPans[8], "%", 0));
        for (int d = 0; d < 9; ++d)
        {
            auto note = intParam((std::string(ids[d]) + "_note").c_str(),
                                 (std::string(names[d]) + " Note").c_str(), 0, 127, kNotes[d]);
            note.automatable = false;
            addParam(note);
            activeBanks_[d].store(0, std::memory_order_relaxed);
        }
        auto role = intParam("legacy_crash_role", "Legacy Crash Role", 7, 8, 7);
        role.automatable = false;
        addParam(role);
        auto percussion = choiceParam("percussion_sound", "Legacy Perc", {"Off", "Cowbell"}, 1);
        percussion.automatable = false;
        addParam(percussion);
        addParam(floatParam("cowbell_level", "Cowbell Level", 0, 100, 100, "%", 0));
        addParam(floatParam("cowbell_tune", "Cowbell Tune", -6, 6, 0, "st", 1));
        addParam(floatParam("cowbell_length", "Cowbell Length", 10, 100, 100, "%", 0));
        addParam(floatParam("cowbell_pan", "Cowbell Pan", -100, 100, kPans[9], "%", 0));
        auto bellNote = intParam("cowbell_note", "Cowbell Note", 0, 127, kNotes[9]);
        bellNote.automatable = false;
        addParam(bellNote);
        activeBanks_[9].store(0, std::memory_order_relaxed);
        const char* extraIds[] = {"stick", "pedal", "semi"};
        const char* extraNames[] = {"Stick", "Pedal", "Semi"};
        const char* legacySoundNames[] = {"Legacy Stick", "Legacy Pedal", "Legacy Semi"};
        const std::vector<std::string> extraChoices[] = {
            {"Off", "Side-stick"}, {"Off", "Foot-close", "Foot-stomp"},
            {"Off", "Semi 2", "Semi 5", "Semi 1", "Semi 3", "Semi 4", "Semi 6", "Semi 7"}
        };
        for (int i = 0; i < 3; ++i)
        {
            auto sound = choiceParam((std::string(extraIds[i]) + "_sound").c_str(),
                legacySoundNames[i], extraChoices[i]);
            sound.automatable = false;
            addParam(sound);
            activeBanks_[kDrums + i].store(-1, std::memory_order_relaxed);
        }
        for (int i = 0; i < 3; ++i)
        {
            auto note = intParam((std::string(extraIds[i]) + "_note").c_str(),
                (std::string(i == 2 ? "Legacy Semi" : extraNames[i]) + " Note").c_str(), 0, 127, kExtraNotes[i]);
            note.automatable = false;
            addParam(note);
        }
        for (int i = 0; i < 3; ++i)
            addParam(floatParam((std::string(extraIds[i]) + "_level").c_str(),
                (i == 2 ? std::string("Hat Trim") : std::string(extraNames[i]) + " Level").c_str(), 0, 100, 100, "%", 0));
        for (int i = 0; i < 3; ++i)
            addParam(floatParam((std::string(extraIds[i]) + "_chance").c_str(),
                (i == 2 ? std::string("Hat Transition") : std::string(extraNames[i]) + " Chance").c_str(),
                0, i == 2 ? 100 : 25, 0, "%", 1));
        addParam(boolParam("protect_strong", "Protect Strong", true));
        const char* groupIds[] = {"kick", "snare", "hats", "other"};
        const char* groupNames[] = {"Kick", "Snare", "Hats", "Other"};
        const float spreads[] = {2, 5, 5, 3};
        for (int g = 0; g < kGroups; ++g)
        {
            const std::string id = std::string(groupIds[g]) + "_human_";
            const std::string name = std::string(groupNames[g]) + " ";
            addParam(floatParam((id + "level").c_str(), (name + "Level Amt").c_str(), 0, 100, 100, "%", 0));
            addParam(floatParam((id + "pitch").c_str(), (name + "Pitch Amt").c_str(), 0, 100, 100, "%", 0));
            addParam(floatParam((id + "late").c_str(), (name + "Late Amt").c_str(), 0, 100, g == 0 ? 0 : 100, "%", 0));
            addParam(floatParam((id + "velocity").c_str(), (name + "Vel Spread").c_str(), 0, 20, spreads[g], "%", 1));
            addParam(floatParam((id + "drop").c_str(), (name + "Skip").c_str(), 0, 25, 0, "%", 1));
        }
        auto china = choiceParam("china_select", "Legacy China", {"Off", "China 1", "China 2"}, 1);
        china.automatable = false;
        addParam(china);
        auto splash = choiceParam("splash_sound", "Legacy Splash", {"Off", "Splash"}, 1);
        splash.automatable = false;
        addParam(splash);
        addParam(floatParam("splash_level", "Splash Level", 0, 100, 100, "%", 0));
        addParam(floatParam("splash_tune", "Splash Tune", -6, 6, 0, "st", 1));
        addParam(floatParam("splash_length", "Splash Length", 10, 100, 100, "%", 0));
        addParam(floatParam("splash_pan", "Splash Pan", -100, 100, -20, "%", 0));
        auto splashNote = intParam("splash_note", "Splash Note", 0, 127, 95);
        splashNote.automatable = false;
        addParam(splashNote);
        activeBanks_[SplashRole].store(-1, std::memory_order_relaxed);
        auto chinaBank = choiceParam("china_bank", "China Sound", {"China 1", "China 2"});
        chinaBank.automatable = false;
        addParam(chinaBank);
        auto pedalBank = choiceParam("pedal_bank", "Pedal Sound", {"Foot-close", "Foot-stomp"});
        pedalBank.automatable = false;
        addParam(pedalBank);
        auto semiBank = choiceParam("semi_bank", "Closing Hat",
            {"Semi 2", "Semi 5", "Semi 1", "Semi 3", "Semi 4", "Semi 6", "Semi 7"});
        semiBank.automatable = false;
        addParam(semiBank);
        auto openingBank = choiceParam("opening_bank", "Opening Hat",
            {"Semi 2", "Semi 5", "Semi 1", "Semi 3", "Semi 4", "Semi 6", "Semi 7"}, 1);
        openingBank.automatable = false;
        addParam(openingBank);
        addParam(floatParam("hat_window", "Hat Window", 20, 500, 200, "ms", 0));
        activeBanks_[OpeningRole].store(-1, std::memory_order_relaxed);
        std::vector<float> values;
        for (int i = 0; i < numParams(); ++i) values.push_back(param(i).def);
        auto kit = [&](std::array<int, 8> banks, float level, float pitch, float late) {
            for (size_t i = 0; i < banks.size(); ++i)
                values[bankParams_[i]] = static_cast<float>(banks[i] - (i == 6 ? 1 : 0));
            values[LevelRandom] = level; values[PitchRandom] = pitch; values[DelayRandom] = late;
        };
        auto humanize = [&](std::array<float, kGroups> velocity, std::array<float, kGroups> level,
                            std::array<float, kGroups> pitch, std::array<float, kGroups> late,
                            std::array<float, kGroups> skip, std::array<float, 3> chance,
                            int pedal, int semi) {
            for (int g = 0; g < kGroups; ++g)
            {
                values[groupParam(g, GroupVelocity)] = velocity[g];
                values[groupParam(g, GroupLevel)] = level[g];
                values[groupParam(g, GroupPitch)] = pitch[g];
                values[groupParam(g, GroupLate)] = late[g];
                values[groupParam(g, GroupDrop)] = skip[g];
            }
            for (int i = 0; i < 3; ++i) values[StickChance + i] = chance[i];
            values[StickSound] = 1; values[PedalSound] = static_cast<float>(pedal - 1);
            values[SemiSound] = static_cast<float>(semi - 1);
            values[OpeningSound] = values[OpenHatSound] == 2 ? 6 : 1;
            values[SplashSound] = 1; values[ProtectStrong] = 1; values[Repeat] = 0;
        };
        humanize({2,5,5,3}, {35,75,100,50}, {0,60,25,30}, {0,65,100,30},
                 {0,1,2,0}, {3,1,25}, 1, 1);
        for (int i = 0; i < numParams(); ++i) set(i, values[i]);
        addProgram("Tight", values);
        const auto tight = values;
        values[Selection] = 1;
        kit({1, 0, 1, 1, 0, 1, 2, 1}, 0.2f, 1, 0.4f);
        humanize({2,4,5,2}, {30,70,75,50}, {0,50,20,30}, {0,50,85,35},
                 {0,1,2,0}, {4,0,25}, 1, 3);
        addProgram("Round Robin", values);
        values[Selection] = 0;
        kit({0, 1, 0, 2, 1, 2, 2, 1}, 0.6f, 4, 3);
        humanize({3,8,10,5}, {50,100,100,65}, {0,80,40,35}, {0,100,100,65},
                 {0,4,6,1}, {7,3,55}, 1, 4);
        addProgram("Loose", values);
        kit({1, 1, 0, 1, 1, 1, 1, 1}, 0.35f, 2, 1);
        humanize({2,6,7,3}, {40,85,100,60}, {0,70,25,30}, {0,80,100,40},
                 {0,2,3,0}, {5,2,35}, 1, 4);
        addProgram("Alternate", values);
        kit({0, 2, 1, 2, 0, 0, 1, 1}, 0.3f, 2, 0.8f);
        humanize({1,5,6,2}, {30,75,85,45}, {0,50,20,25}, {0,70,90,35},
                 {0,2,3,0}, {0,0,25}, 1, 3);
        addProgram("Side Stick", values);
        kit({1, 1, 2, 0, 1, 2, 1, 1}, 0.4f, 2.5f, 1.5f);
        humanize({2,6,8,4}, {40,85,100,60}, {0,65,30,35}, {0,85,100,45},
                 {0,2,4,0}, {6,0,40}, 2, 4);
        addProgram("China", values);
        values = tight;
        values[ChinaSelect] = 1;
        humanize({2,6,7,3}, {50,85,100,50}, {0,70,25,30}, {0,80,100,40},
                 {0,3,4,0}, {6,2,40}, 1, 1);
        addProgram("Expressive", values);
        const bool loaded = replaceKit(selectedBanks());
        publishBanks();
        loadState_.store(loaded ? LoadState::Ready : LoadState::Failed, std::memory_order_release);
        try
        {
            worker_ = std::thread([this] { loadWorker(); });
            loaderAvailable_.store(true, std::memory_order_relaxed);
        }
        catch (const std::system_error& error)
        {
            mpc::log("Cannot start kit loader: %s", error.what());
            clearKit(); publishBanks();
            loadState_.store(LoadState::Failed, std::memory_order_release);
        }
        catch (const std::bad_alloc&)
        {
            mpc::log("Cannot start kit loader: insufficient memory");
            clearKit(); publishBanks();
            loadState_.store(LoadState::Failed, std::memory_order_release);
        }
        updateReady();
    }

    ~SalamanderKit() override
    {
        quit_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
    }

    size_t sampleMemoryBytes() const { return sampleBytes_.load(std::memory_order_relaxed); }

    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.push_back(7);
        const float mode = getNormalised(NoteMap);
        uint32_t bits;
        std::memcpy(&bits, &mode, sizeof(bits));
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(bits >> (i * 8)));
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (size == 5 && data[0] >= 2 && data[0] <= 7)
        {
            uint32_t bits = 0;
            for (int i = 0; i < 4; ++i) bits |= static_cast<uint32_t>(data[i + 1]) << (i * 8);
            float mode;
            std::memcpy(&mode, &bits, sizeof(mode));
            if (std::isfinite(mode) && mode >= 0 && mode <= 1)
            {
                stateError_.store(false, std::memory_order_relaxed);
                if (data[0] == 2)
                {
                    for (int i = PercussionSound; i < numParams(); ++i) set(i, param(i).def);
                    set(PercussionSound, 0);
                    int note = kNotes[9];
                    for (;;)
                    {
                        bool used = false;
                        for (int d = 0; d < 9; ++d) used |= getInt(noteParam(d)) == note;
                        if (!used) break;
                        note = (note + 1) % 128;
                    }
                    set(PercussionNote, static_cast<float>(note));
                }
                if (data[0] < 4) resetHumanControls();
                if (data[0] < 5) migrateSplitCymbals();
                if (data[0] < 6) migrateAlwaysActive();
                if (data[0] < 4)
                    for (int role = kDrums; role < SplashRole; ++role) avoidNoteCollision(role);
                if (data[0] < 5 && getInt(AccentSound) != 3) avoidNoteCollision(SplashRole);
                // Note callbacks run during restoration; retain the exact saved mapping value.
                setNormalised(NoteMap, mode);
                updateReady();
                return;
            }
        }
        if (size != 0 && !(size == 1 && data[0] == 1))
        {
            mpc::log("Unsupported Salamander Kit state extension; muted. Load a valid state or reload the plugin.");
            stateError_.store(true, std::memory_order_relaxed);
            updateReady();
            return;
        }
        stateError_.store(false, std::memory_order_relaxed);
        const int mode = std::min(getInt(NoteMap), 2);
        if (size == 0)
            for (int i = 0; i < 4; ++i) set(KickSound + i, 0);
        const int oldCrash = getInt(CrashSound);
        std::array<float, DrumParams> oldControls{};
        for (int p = 0; p < DrumParams; ++p) oldControls[p] = get(drumParam(7, p));
        for (int i = CrashSelect; i < numParams(); ++i) set(i, param(i).def);
        resetHumanControls();
        set(CrashSelect, oldCrash < 3 ? oldCrash : 0);
        set(AccentSound, oldCrash < 3 ? 0 : oldCrash - 2);
        set(PercussionSound, 0);
        static constexpr int gm[] = {36, 38, 42, 46, 45, 48, 51, 49};
        std::array<int, kDrums> notes = kNotes;
        for (int d = 0; d < kLegacyDrums; ++d)
            notes[d] = mode == 0 ? 36 + d : mode == 1 ? gm[d] : getInt(RootNote) + kScaleOffsets[d];
        if (mode == 2 && getInt(RootNote) <= 113) notes[8] = getInt(RootNote) + 14;
        while (std::find(notes.begin(), notes.begin() + 8, notes[8]) != notes.begin() + 8)
            notes[8] = (notes[8] + 1) % 128;
        if (oldCrash >= 3)
        {
            std::swap(notes[7], notes[8]);
            set(LegacyCrashRole, 8);
            for (int p = 0; p < DrumParams; ++p)
            {
                set(drumParam(8, p), oldControls[p]);
                set(drumParam(7, p), param(drumParam(7, p)).def);
            }
        }
        while (std::find(notes.begin(), notes.begin() + 9, notes[9]) != notes.begin() + 9)
            notes[9] = (notes[9] + 1) % 128;
        for (int d = 0; d < kDrums; ++d) set(noteParam(d), static_cast<float>(notes[d]));
        migrateSplitCymbals();
        migrateAlwaysActive();
        for (int role = kDrums; role < kRoles; ++role)
            if (role != SplashRole || oldCrash != 5) avoidNoteCollision(role);
        set(NoteMap, static_cast<float>(mode));
        set(LearnRoot, 0);
        updateReady();
    }

    void parameterChanged(int index, float) override
    {
        if (isNoteParam(index) && (index < StickNote || index == SplashNote)) set(NoteMap, 3);
        if (std::find(bankParams_.begin(), bankParams_.end(), index) == bankParams_.end() ||
            !loaderAvailable_.load(std::memory_order_relaxed)) return;
        auto state = loadState_.load(std::memory_order_acquire);
        const bool matches = matchesLoadedBanks();
        if ((state == LoadState::Ready || state == LoadState::Failed) && !matches)
            loadState_.compare_exchange_strong(state, LoadState::Requested, std::memory_order_acq_rel);
        else if (state == LoadState::Requested && matches)
            loadState_.compare_exchange_strong(state, LoadState::Ready, std::memory_order_acq_rel);
        updateReady();
    }

    void prepare(double rate, int) override
    {
        rate_ = rate;
        fadeFrames_ = std::max(1, static_cast<int>(rate * 0.005));
        semiFadeFrames_ = std::max(1, static_cast<int>(rate * 0.03));
        master_.setTime(10, rate);
        for (int d = 0; d < kRoles; ++d)
        {
            levels_[d].setTime(10, rate);
            if (independentControls(d)) pans_[d].setTime(10, rate);
        }
    }

    void reset() override
    {
        silence();
        master_.snap(dbToGain(get(Master) + 3.0f));
        for (int d = 0; d < kRoles; ++d)
        {
            levels_[d].snap(get(drumParam(d, Level)) * 0.01f);
            if (independentControls(d)) pans_[d].snap(get(drumParam(d, Pan)) * 0.01f);
        }
        seed_ = getInt(Seed);
        selection_ = getInt(Selection);
        const auto state = loadState_.load(std::memory_order_acquire);
        if (state == LoadState::Ready || state == LoadState::Requested || state == LoadState::Complete)
            resetSelection();
        wasPlaying_ = false;
        previousPpq_ = 0;
        previousPpqValid_ = false;
    }

    bool formatValue(int index, float value, std::string& out) override
    {
        if (index == KitStatus)
        {
            const auto state = loadState_.load(std::memory_order_acquire);
            out = stateError_.load(std::memory_order_relaxed) ? "STATE" :
                state == LoadState::Failed || state == LoadState::CompleteFailed ? "MISSING" :
                state == LoadState::Requested || (state == LoadState::Ready && !matchesLoadedBanks()) ? "Pending" :
                state == LoadState::Loading || state == LoadState::Complete ? "Loading" :
                "Ready";
            return true;
        }
        if (isNoteParam(index))
        {
            static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            const int note = mpc::clamp(static_cast<int>(std::lround(value)), 0, 127);
            out = names[note % 12] + std::to_string(note / 12 - 2);
            return true;
        }
        for (int d = 0; d < kRoles; ++d)
            if (index == drumParam(d, Pan))
            {
                const int pan = static_cast<int>(std::lround(value));
                out = pan == 0 ? "C" : std::to_string(std::abs(pan)) + (pan < 0 ? "L" : "R");
                return true;
            }
        if (!param(index).unit.empty())
        {
            out = param(index).display(value) + " " + param(index).unit;
            return true;
        }
        return false;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const bool firstBlock = !hasProcessed_;
        hasProcessed_ = true;
        auto state = loadState_.load(std::memory_order_acquire);
        if (state == LoadState::Ready && !matchesLoadedBanks())
        {
            loadState_.compare_exchange_strong(state, LoadState::Requested, std::memory_order_acq_rel);
            state = loadState_.load(std::memory_order_acquire);
        }
        if (state == LoadState::Complete)
        {
            silence();
            resetSelection();
            state = matchesLoadedBanks() ? LoadState::Ready : LoadState::Requested;
            loadState_.store(state, std::memory_order_release);
        }
        if (state == LoadState::CompleteFailed)
        {
            state = LoadState::Failed;
            loadState_.store(state, std::memory_order_release);
        }
        if (state == LoadState::Requested &&
            (firstBlock || !(ctx.transport.valid && ctx.transport.playing)))
        {
            // The worker cannot touch banks until this callback releases ownership.
            silence();
            state = LoadState::Loading;
            loadState_.store(state, std::memory_order_release);
        }
        updateReady();
        if (state == LoadState::Loading || state == LoadState::Failed || stateError_.load(std::memory_order_relaxed))
        {
            for (int frame = 0; frame < ctx.numFrames; ++frame)
                ctx.outputs[0][frame] = ctx.outputs[1][frame] = 0;
            return;
        }
        const int seed = getInt(Seed), selection = getInt(Selection);
        const auto& transport = ctx.transport;
        const bool started = transport.valid && transport.playing && !wasPlaying_;
        const bool looped = transport.valid && transport.playing && wasPlaying_ &&
            transport.ppqValid && previousPpqValid_ && transport.ppqPos + 1e-6 < previousPpq_;
        if (seed != seed_ || selection != selection_ || started || (getBool(Repeat) && looped))
        {
            seed_ = seed;
            selection_ = selection;
            resetSelection();
        }
        wasPlaying_ = transport.valid && transport.playing;
        previousPpq_ = transport.ppqPos;
        previousPpqValid_ = transport.valid && transport.ppqValid;
        map_ = getInt(NoteMap);
        root_ = getInt(RootNote);
        velocityResponse_ = get(Velocity) * 0.01f;
        levelRandom_ = get(LevelRandom);
        pitchRandom_ = get(PitchRandom);
        delayRandom_ = get(DelayRandom);
        protectStrong_ = getBool(ProtectStrong);
        for (int g = 0; g < kGroups; ++g)
            for (int p = 0; p < GroupParams; ++p)
                human_[g][p] = get(groupParam(g, p));
        for (int i = 0; i < 3; ++i) chances_[i] = get(StickChance + i) * 0.01f;
        hatWindowFrames_ = get(HatWindow) * rate_ * 0.001;
        master_.setTarget(dbToGain(get(Master) + 3.0f));
        for (int d = 0; d < kRoles; ++d)
        {
            levels_[d].setTarget(get(drumParam(d, Level)) * 0.01f);
            if (independentControls(d))
            {
                pans_[d].setTarget(get(drumParam(d, Pan)) * 0.01f);
                tunes_[d] = get(drumParam(d, Tune));
                lengths_[d] = get(drumParam(d, Length)) * 0.01f;
            }
        }
        int position = 0;
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            const auto& event = ctx.midi[i];
            const int offset = mpc::clamp(event.sampleOffset, position, ctx.numFrames);
            render(ctx, position, offset);
            position = offset;
            if (event.isAllNotesOff()) silence();
            else if (event.isNoteOn())
            {
                if (map_ == 3)
                {
                    for (int d = 0; d < kRoles; ++d)
                        if (playableRole(d) && event.note() == getInt(noteParam(d)))
                            trigger(d, mpc::clamp(event.velocity(), 1, 127));
                    continue;
                }
                const int drum = mapNote(event.note());
                for (int d = kLegacyDrums; d < kRoles; ++d)
                    if (playableRole(d) && d != drum && event.note() == getInt(noteParam(d)))
                        trigger(d, mpc::clamp(event.velocity(), 1, 127));
                if (drum >= 0) trigger(drum, mpc::clamp(event.velocity(), 1, 127));
            }
        }
        render(ctx, position, ctx.numFrames);
    }

private:
    enum class LoadState { Ready, Requested, Loading, Complete, CompleteFailed, Failed };
    static constexpr std::array<int, 13> bankDrums_{{0, 1, 2, 3, 6, 7, 8, 9, 10, 11, 12, SplashRole, OpeningRole}};
    static constexpr std::array<int, 13> bankParams_{{KickSound, SnareSound, ClosedHatSound, OpenHatSound,
        RideSound, CrashSelect, ChinaSelect, PercussionSound, StickSound, PedalSound, SemiSound, SplashSound, OpeningSound}};
    struct LayerInfo { int low = 1, high = 127, count = 0; float gain = 0; };
    struct BankInfo { std::array<LayerInfo, kLayers> layers; int count = 0; };
    struct SampleBank
    {
        BankInfo info;
        std::array<std::array<PcmSample, kHits>, kLayers> layers;
        bool loaded = false;
    };

    struct Pool
    {
        const std::array<PcmSample, kHits>* samples = nullptr;
        std::array<int, kHits> order{};
        mpc::dsp::Xorshift32 random{1234};
        int low = 1, high = 127, count = 0, cursor = 0, last = -1;
        float gain = 1;

        int choose(int mode)
        {
            int hit = 0;
            if (mode == 0)
            {
                if (cursor == 0)
                {
                    for (int i = 0; i < count; ++i) order[i] = i;
                    for (int i = count - 1; i > 0; --i)
                    {
                        const int j = static_cast<int>(random.next() % static_cast<uint32_t>(i + 1));
                        std::swap(order[i], order[j]);
                    }
                    if (count > 1 && order[0] == last) std::swap(order[0], order[1]);
                }
                hit = order[cursor];
                cursor = (cursor + 1) % count;
            }
            else if (mode == 1) { hit = cursor; cursor = (cursor + 1) % count; }
            else if (mode == 2 && count > 1)
            {
                const int choices = last < 0 ? count : count - 1;
                hit = static_cast<int>(random.next() % static_cast<uint32_t>(choices));
                if (last >= 0 && hit >= last) ++hit;
            }
            last = hit;
            return hit;
        }
    };
    struct Drum
    {
        std::array<Pool, kLayers> layers;
        int count = 0;
        mpc::dsp::Xorshift32 random{1234};
    };
    struct HumanRandom
    {
        mpc::dsp::Xorshift32 velocity{1234}, omission{1234}, articulation{1234};
    };
    enum class Hat { None, Closed, Semi, Open };
    struct Voice
    {
        const PcmSample* sample = nullptr;
        double position = 0, increment = 1, end = 0;
        float gain = 1, fadeStart = 1;
        int drum = 0, variant = 0, wait = 0, fade = -1, fadeLength = 1;
        Hat hat = Hat::None;
        bool closing = false;
        uint64_t order = 0;
        bool started = false;
    };

    void resetHumanControls()
    {
        for (int i = StickSound; i < numParams(); ++i) set(i, param(i).def);
        for (int g = 0; g < kGroups; ++g)
        {
            set(groupParam(g, GroupVelocity), 0);
            set(groupParam(g, GroupLate), 100);
        }
    }

    void migrateSplitCymbals()
    {
        for (int i = LegacyChinaSelect; i < numParams(); ++i) set(i, param(i).def);
        const int old = getInt(AccentSound);
        set(LegacyChinaSelect, old < 3 ? static_cast<float>(old) : 0);
        set(SplashSound, old == 3 ? 1 : 0);
        if (old != 3) return;
        for (int p = 0; p < DrumParams; ++p) set(drumParam(SplashRole, p), get(drumParam(8, p)));
        set(SplashNote, get(noteParam(8)));
        int note = kNotes[8];
        for (;;)
        {
            bool used = false;
            for (int d = 0; d < kRoles; ++d)
                if (playableRole(d) && d != 8) used |= getInt(noteParam(d)) == note;
            if (!used) break;
            note = (note + 1) % 128;
        }
        set(noteParam(8), static_cast<float>(note));
    }

    void migrateAlwaysActive()
    {
        set(ChinaSelect, static_cast<float>(std::max(0, getInt(LegacyChinaSelect) - 1)));
        set(PedalSound, static_cast<float>(std::max(0, getInt(LegacyPedalSound) - 1)));
        set(SemiSound, static_cast<float>(std::max(0, getInt(LegacySemiSound) - 1)));
    }

    void avoidNoteCollision(int role)
    {
        if (!playableRole(role)) return;
        int note = getInt(noteParam(role));
        for (;;)
        {
            bool used = false;
            for (int d = 0; d < kRoles; ++d)
                if (playableRole(d) && d != role) used |= getInt(noteParam(d)) == note;
            if (!used) break;
            note = (note + 1) % 128;
        }
        set(noteParam(role), static_cast<float>(note));
    }

    int legacyCrash() const
    { return getInt(LegacyCrashRole) == 8 && getInt(AccentSound) == 3 ? SplashRole : getInt(LegacyCrashRole); }

    std::array<int, kRoles> selectedBanks() const
    {
        std::array<int, kRoles> result{};
        for (size_t i = 0; i < 8; ++i)
            result[bankDrums_[i]] = bankDrums_[i] == 9 ? 0 : getInt(bankParams_[i]);
        result[10] = 2;
        result[11] = getInt(PedalSound) + 1;
        result[12] = getInt(SemiSound) + 1;
        result[SplashRole] = 2;
        result[OpeningRole] = getInt(OpeningSound) + 1;
        return result;
    }

    bool matchesLoadedBanks() const
    {
        const auto selected = selectedBanks();
        for (int d = 0; d < kRoles; ++d)
            if (selected[d] != activeBanks_[d].load(std::memory_order_relaxed)) return false;
        return true;
    }

    void publishBanks()
    {
        for (int d = 0; d < kRoles; ++d)
            activeBanks_[d].store(loadedSelections_[d], std::memory_order_relaxed);
    }

    void updateReady()
    {
        set(KitStatus, loadState_.load(std::memory_order_acquire) == LoadState::Ready &&
            matchesLoadedBanks() && !stateError_.load(std::memory_order_relaxed) ? 1.0f : 0.0f);
    }

    void clearKit()
    {
        for (auto& drum : drums_) drum = Drum{};
        for (auto& row : sampleBanks_)
            for (auto& bank : row) bank = SampleBank{};
        loadedSelections_.fill(-1);
        sampleBytes_.store(0, std::memory_order_relaxed);
    }

    bool replaceKit(const std::array<int, kRoles>& selected)
    {
        bool loaded = false;
        try { loaded = loadKit(selected); }
        catch (const std::bad_alloc&) { mpc::log("Insufficient memory loading selected kit"); }
        catch (const std::length_error&) { mpc::log("Selected kit contains an oversized resource"); }
        if (loaded) loadedSelections_ = selected;
        else
        {
            clearKit();
            mpc::log("Salamander Kit is muted: invalid/missing Content. Stop playback, select a valid sound or reinstall the complete folder.");
        }
        return loaded;
    }

    void loadWorker()
    {
        auto lastAttempt = selectedBanks();
        while (!quit_.load(std::memory_order_acquire))
        {
            auto state = loadState_.load(std::memory_order_acquire);
            if ((state == LoadState::Ready || state == LoadState::Failed) && selectedBanks() != lastAttempt)
                loadState_.compare_exchange_strong(state, LoadState::Requested, std::memory_order_acq_rel);
            else if (state == LoadState::Loading)
            {
                auto selected = selectedBanks();
                // Coalesce Q-Link motion and multi-parameter preset/state updates.
                while (!quit_.load(std::memory_order_acquire))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    const auto latest = selectedBanks();
                    if (latest == selected) break;
                    selected = latest;
                }
                if (quit_.load(std::memory_order_acquire)) break;
                const bool loaded = replaceKit(selected);
                lastAttempt = selected;
                publishBanks();
                loadState_.store(loaded ? LoadState::Complete : LoadState::CompleteFailed,
                                 std::memory_order_release);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    bool loadKit(const std::array<int, kRoles>& selected)
    {
        std::array<std::array<bool, kMaxBanks>, kDrums> needed{};
        for (int d = 0; d < kRoles; ++d)
        {
            if ((selected[d] < 0 && !(d >= 8 && selected[d] == -1)) ||
                selected[d] >= kBankCounts[bankOrigin(d)])
            { mpc::log("Invalid bank selection for drum %d", d); return false; }
            if (selected[d] >= 0) needed[bankOrigin(d)][selected[d]] = true;
        }
        std::string text;
        if (!mpc::readTextFile(mpc::contentPath("kit.txt"), text))
        {
            mpc::log("Cannot read Content/kit.txt");
            return false;
        }
        std::istringstream lines(text);
        std::string signature;
        std::getline(lines, signature);
        if (!signature.empty() && signature.back() == '\r') signature.pop_back();
        if (signature != "SALAMANDER4") { mpc::log("Unsupported kit manifest"); return false; }
        std::string line;
        std::array<std::array<BankInfo, kMaxBanks>, kDrums> definitions{};
        size_t residentBytes = 0, recordings = 0;
        while (std::getline(lines, line))
        {
            if (line.empty()) continue;
            std::istringstream row(line);
            int d, b, l, low, high, count;
            float gain;
            std::string extra;
            if (!(row >> d >> b >> l >> low >> high >> count >> gain) || (row >> extra) ||
                d < 0 || d >= kDrums || b < 0 || b >= kBankCounts[d] ||
                l < 0 || l >= kLayers || low < 1 ||
                high > 127 || high < low || count < 1 || count > kHits ||
                !std::isfinite(gain) || gain < -60 || gain > 0 ||
                l != definitions[d][b].count)
            {
                mpc::log("Invalid kit row: %s", line.c_str());
                return false;
            }
            auto& bank = definitions[d][b];
            if (low != (l == 0 ? 1 : bank.layers[l - 1].high + 1))
            {
                mpc::log("Kit velocity layers must cover 1-127 without gaps");
                return false;
            }
            bank.layers[l] = {low, high, count, gain};
            ++bank.count;
        }
        for (int d = 0; d < kDrums; ++d)
            for (int b = 0; b < kBankCounts[d]; ++b)
            {
                const auto& bank = definitions[d][b];
                if (bank.count == 0 || bank.layers[bank.count - 1].high != 127)
                { mpc::log("Incomplete kit bank velocity coverage"); return false; }
            }
        // Only the stopped-transport worker mutates PCM ownership; voices never own it.
        for (auto& drum : drums_) drum = Drum{};
        for (int d = 0; d < kDrums; ++d)
            for (int b = 0; b < kBankCounts[d]; ++b)
                if (!needed[d][b]) sampleBanks_[d][b] = SampleBank{};
        for (int d = 0; d < kDrums; ++d)
        {
            for (int b = 0; b < kBankCounts[d]; ++b)
            {
                auto& storage = sampleBanks_[d][b];
                if (!needed[d][b] || storage.loaded) continue;
                const auto& bank = definitions[d][b];
                storage.info = bank;
                for (int l = 0; l < bank.count; ++l)
                {
                    for (int h = 0; h < bank.layers[l].count; ++h)
                    {
                        const std::string stem = std::to_string(d) + "_" +
                            (b == 0 ? "" : std::to_string(b) + "_");
                        const std::string path = mpc::contentPath("Samples/" + stem +
                            std::to_string(l) + "_" + std::to_string(h) + ".wav");
                        auto& sample = storage.layers[l][h];
                        std::vector<uint8_t> bytes;
                        if (!mpc::readFile(path, bytes) || !sample.parse(bytes))
                        {
                            mpc::log("Missing/invalid PCM16 mono/stereo sample: %s", path.c_str());
                            return false;
                        }
                    }
                }
                storage.loaded = true;
            }
        }
        for (int d = 0; d < kRoles; ++d)
        {
            if (selected[d] < 0) continue;
            const int origin = bankOrigin(d), b = selected[d];
            auto& drum = drums_[d];
            const auto& info = sampleBanks_[origin][b].info;
            drum.count = info.count;
            for (int l = 0; l < drum.count; ++l)
            {
                auto& pool = drum.layers[l];
                pool.samples = &sampleBanks_[origin][b].layers[l];
                pool.low = info.layers[l].low; pool.high = info.layers[l].high;
                pool.count = info.layers[l].count; pool.gain = dbToGain(info.layers[l].gain);
            }
        }
        for (const auto& row : sampleBanks_)
            for (const auto& bank : row)
                if (bank.loaded)
                    for (const auto& layer : bank.layers)
                        for (const auto& sample : layer)
                        {
                            residentBytes += sample.pcm.capacity() * sizeof(int16_t);
                            if (!sample.pcm.empty()) ++recordings;
                        }
        sampleBytes_.store(residentBytes, std::memory_order_relaxed);
        mpc::log("Loaded %zu PCM16 recordings: %.1f MiB sample buffers",
                 recordings, residentBytes / 1048576.0);
        return true;
    }

    void resetSelection()
    {
        lastHat_ = Hat::None;
        hatFrame_ = lastHatFrame_ = 0;
        for (int d = 0; d < kRoles; ++d)
        {
            const int origin = d == SplashRole && getInt(AccentSound) == 3 ?
                (getInt(LegacyCrashRole) == 8 ? 7 : 8) : d == 8 && getInt(LegacyCrashRole) == 8 ? 7 : d;
            drums_[d].random.reseed(static_cast<uint32_t>(seed_) + 7919u * (origin + 1));
            humanRandom_[d].velocity.reseed(static_cast<uint32_t>(seed_) + 15485863u * (d + 1));
            humanRandom_[d].omission.reseed(static_cast<uint32_t>(seed_) + 32452843u * (d + 1));
            humanRandom_[d].articulation.reseed(static_cast<uint32_t>(seed_) + 49979687u * (d + 1));
            for (int l = 0; l < drums_[d].count; ++l)
            {
                auto& pool = drums_[d].layers[l];
                pool.random.reseed(static_cast<uint32_t>(seed_) + 104729u * (origin * kLayers + l + 1));
                pool.cursor = 0; pool.last = -1;
            }
        }
    }

    void silence()
    {
        for (auto& voice : voices_) voice = Voice{};
        lastHat_ = Hat::None;
    }

    int mapNote(int note) const
    {
        if (note == getInt(PercussionNote)) return 9;
        const int crash = legacyCrash(), alternate = crash == 7 ? 8 : 7;
        if (map_ == 0)
        {
            if (note >= 36 && note < 36 + kLegacyDrums) return note == 43 ? crash : note - 36;
            if (note == getInt(noteParam(alternate))) return alternate;
            return -1;
        }
        if (map_ == 2)
        {
            for (int drum = 0; drum < kLegacyDrums; ++drum)
                if (note == root_ + kScaleOffsets[drum]) return drum == 7 ? crash : drum;
            if (note == getInt(noteParam(alternate))) return alternate;
            return -1;
        }
        switch (note)
        {
            case 35: case 36: return 0;
            case 38: case 40: return 1;
            case 42: case 44: return 2;
            case 46: return 3;
            case 41: case 43: case 45: return 4;
            case 47: case 48: case 50: return 5;
            case 51: case 59: return 6;
            case 49: case 57: return crash;
            default: return note == getInt(noteParam(alternate)) ? alternate : -1;
        }
    }

    void trigger(int d, int velocity)
    {
        if (drums_[d].count == 0) return;
        const auto& human = human_[groupFor(d)];
        auto& random = humanRandom_[d];
        const float protect = protection(velocity, protectStrong_);
        const float drop = d == 11 ? 0 : human[GroupDrop] * 0.01f * protect;
        if (drop > 0 && random.omission.nextFloat() < drop) return;
        int variant = d;
        float stick = 0, pedal = 0, semi = 0;
        if (d == 1 && loadedSelections_[d] != 2 && drums_[10].count > 0)
            stick = chances_[0] * protect;
        if (d == 2 && loadedSelections_[d] == 0 && drums_[11].count > 0)
            pedal = chances_[1];
        const Hat requested = d == 2 || d == 11 ? Hat::Closed : d == 3 ? Hat::Open : Hat::None;
        const int transition = d == 3 ? OpeningRole : 12;
        if ((d == 3 || (d == 2 && loadedSelections_[d] == 0)) &&
            lastHat_ != Hat::None && requested != lastHat_ &&
            static_cast<double>(hatFrame_ - lastHatFrame_) < hatWindowFrames_ &&
            loadedSelections_[d] != loadedSelections_[transition])
            semi = std::min(chances_[2], 1.0f - pedal);
        if (stick + pedal + semi > 0)
        {
            const float draw = random.articulation.nextFloat();
            if (draw < stick) variant = 10;
            else if (draw < stick + pedal) variant = 11;
            else if (draw < stick + pedal + semi) variant = transition;
        }
        if (requested != Hat::None)
        {
            // A partial replacement does not change the intended pedal position.
            lastHat_ = requested;
            lastHatFrame_ = hatFrame_;
        }
        velocity = variedVelocity(velocity, human[GroupVelocity], random.velocity);
        auto& drum = drums_[variant];
        int layer = 0;
        while (layer + 1 < drum.count && velocity > drum.layers[layer].high) ++layer;
        auto& pool = drum.layers[layer];
        const auto& sample = (*pool.samples)[pool.choose(selection_)];
        Voice* available = nullptr;
        for (auto& voice : voices_)
            if (!voice.sample) { available = &voice; break; }
        if (!available)
        {
            available = &voices_[0];
            for (auto& voice : voices_)
                if (voice.order < available->order) available = &voice;
        }
        auto& voice = *available;
        voice = Voice{};
        voice.sample = &sample;
        voice.drum = d;
        voice.variant = variant;
        const int origin = bankOrigin(variant);
        voice.hat = origin == 2 ? Hat::Closed : origin == 3 ?
            (loadedSelections_[variant] == 0 ? Hat::Open : Hat::Semi) : Hat::None;
        voice.closing = requested == Hat::Closed;
        voice.order = ++order_;
        auto& variation = drums_[d].random;
        const int parent = parentDrum(d);
        const float pitch = tunes_[parent] +
            variation.nextBipolar() * pitchRandom_ * human[GroupPitch] * 0.0001f;
        voice.increment = sample.sampleRate / rate_ * mpc::dsp::semitonesToRatio(pitch);
        voice.end = std::max(2.0, sample.numFrames() * static_cast<double>(lengths_[parent]));
        const float velocityGain = std::pow(velocity / 127.0f, 2 * velocityResponse_);
        voice.gain = pool.gain * velocityGain *
            dbToGain(variation.nextBipolar() * levelRandom_ * human[GroupLevel] * 0.01f);
        voice.wait = static_cast<int>(variation.nextFloat() * delayRandom_ * human[GroupLate] * 0.00001 * rate_);
    }

    void render(mpc::ProcessContext& ctx, int begin, int end)
    {
        for (int frame = begin; frame < end; ++frame)
        {
            ++hatFrame_;
            float left = 0, right = 0;
            float levels[kRoles], pans[kRoles];
            for (int d = 0; d < kRoles; ++d)
            {
                levels[d] = levels_[d].process();
                if (independentControls(d)) pans[d] = pans_[d].process();
            }
            // Choke at the delayed onset, before mixing any voice for this frame.
            for (auto& voice : voices_)
            {
                if (!voice.sample || voice.started || voice.wait > 0) continue;
                voice.started = true;
                if (voice.hat == Hat::Closed || voice.hat == Hat::Semi)
                    for (auto& other : voices_)
                        if (other.sample && other.order < voice.order &&
                            (other.hat == Hat::Open || (voice.closing && other.hat == Hat::Semi)))
                        {
                            if (!other.started) other.sample = nullptr;
                            else
                            {
                                const int frames = voice.hat == Hat::Closed ? fadeFrames_ : semiFadeFrames_;
                                if (other.fade < 0 || other.fade > frames)
                                {
                                    other.fadeStart = other.fade < 0 ? 1.0f :
                                        other.fadeStart * other.fade / other.fadeLength;
                                    other.fade = other.fadeLength = frames;
                                }
                            }
                        }
            }
            for (auto& voice : voices_)
            {
                if (!voice.sample) continue;
                if (voice.wait > 0) { --voice.wait; continue; }
                if (voice.position >= voice.end - 1 || voice.fade == 0)
                { voice.sample = nullptr; continue; }
                const size_t index = static_cast<size_t>(voice.position);
                const float fraction = static_cast<float>(voice.position - index);
                const auto& sample = *voice.sample;
                const float leftA = sample.read(index, 0), leftB = sample.read(index + 1, 0);
                const float sampleLeft = leftA + fraction * (leftB - leftA);
                float sampleRight = sampleLeft;
                if (sample.channels == 2)
                {
                    const float rightA = sample.read(index, 1), rightB = sample.read(index + 1, 1);
                    sampleRight = rightA + fraction * (rightB - rightA);
                }
                const float tail = static_cast<float>((voice.end - 1 - voice.position) / voice.increment);
                const float fade = std::min(1.0f, tail / fadeFrames_) *
                    (voice.fade < 0 ? 1.0f : voice.fadeStart * voice.fade / voice.fadeLength);
                const float balance = voice.variant == voice.drum ? 1.0f : levels[voice.variant];
                const float gain = voice.gain * levels[voice.drum] * balance * fade;
                const float pan = pans[parentDrum(voice.drum)];
                left += sampleLeft * gain * (pan > 0 ? 1 - pan : 1);
                right += sampleRight * gain * (pan < 0 ? 1 + pan : 1);
                voice.position += voice.increment;
                if (voice.fade > 0) --voice.fade;
            }
            const float master = master_.process();
            ctx.outputs[0][frame] = mpc::clamp(left * master, -1.0f, 1.0f);
            ctx.outputs[1][frame] = mpc::clamp(right * master, -1.0f, 1.0f);
        }
    }

    std::array<std::array<SampleBank, kMaxBanks>, kDrums> sampleBanks_;
    std::array<Drum, kRoles> drums_;
    std::array<HumanRandom, kRoles> humanRandom_;
    std::array<Voice, kVoices> voices_;
    std::array<mpc::dsp::Smoother, kRoles> levels_;
    std::array<mpc::dsp::Smoother, kRoles> pans_;
    std::array<std::array<float, GroupParams>, kGroups> human_{};
    std::array<float, 3> chances_{};
    std::array<float, kRoles> tunes_{}, lengths_{};
    mpc::dsp::Smoother master_;
    double rate_ = 44100, previousPpq_ = 0;
    double hatWindowFrames_ = 8820;
    uint64_t hatFrame_ = 0, lastHatFrame_ = 0;
    Hat lastHat_ = Hat::None;
    uint64_t order_ = 0;
    int fadeFrames_ = 220, semiFadeFrames_ = 1323, seed_ = 1234, selection_ = 0, map_ = 2, root_ = kDefaultRoot;
    float velocityResponse_ = 1, levelRandom_ = 0, pitchRandom_ = 0, delayRandom_ = 0;
    bool wasPlaying_ = false, previousPpqValid_ = false, hasProcessed_ = false, protectStrong_ = true;
    std::atomic<bool> stateError_{false};
    std::array<int, kRoles> loadedSelections_{};
    std::array<std::atomic<int>, kRoles> activeBanks_;
    std::atomic<LoadState> loadState_{LoadState::Failed};
    std::atomic<size_t> sampleBytes_{0};
    std::atomic<bool> quit_{false};
    std::atomic<bool> loaderAvailable_{false};
    std::thread worker_;
};

MPC_PLUGIN_ENTRY(SalamanderKit)
