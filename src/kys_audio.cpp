#include "kys_audio.h"
#include "kys_resource_handle.h"
#include "filefunc.h"
#include <SDL3_mixer/SDL_mixer.h>
#include <array>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#ifdef __EMSCRIPTEN__
#include "kys_web.h"
#include <emscripten.h>
#endif

namespace kysppc
{
using AudioHandle = ResourceHandle<MIX_Audio, MIX_DestroyAudio>;
using MixerHandle = ResourceHandle<MIX_Mixer, MIX_DestroyMixer>;

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void web_audio_focus(MIX_Mixer* mixer, int active)
{ MIX_SetMixerGain(mixer, active ? 1.0f : 0.0f); }

// Browser events still run when the game loop is throttled in a background tab.
EM_JS(void, watchAudioFocus, (MIX_Mixer* mixer), {
    Module.audioFocusController?.abort();
    if (!mixer) return;
    const controller = Module.audioFocusController = new AbortController();
    const options = {signal: controller.signal};
    const update = () => _web_audio_focus(mixer, !document.hidden && document.hasFocus());
    document.addEventListener('visibilitychange', update, options);
    window.addEventListener('blur', update, options);
    window.addEventListener('focus', update, options);
    update();
});
#endif

namespace
{
// Numbered resources use independent DOS banks. Effects and attacks share a mixer pool.
constexpr size_t musicSlots = 200, effectSlots = 300, attackSlots = 200, soundTracks = 10;
constexpr int sampleRate = 22'500, fadeInMs = 50, loopForever = -1;

struct MixerSession
{
    bool initialized = MIX_Init();

    ~MixerSession()
    {
        if (initialized) MIX_Quit();
    }
};
}

struct AudioPlayer::Impl
{
    // Destroy the mixer and its borrowed tracks before the clips, then shut down SDL_mixer.
    MixerSession session;
    std::array<AudioHandle, musicSlots> music;
    std::array<AudioHandle, effectSlots> effects;
    std::array<AudioHandle, attackSlots> attacks;
    MixerHandle mixer;
    MIX_Track* musicTrack = nullptr;
    std::array<MIX_Track*, soundTracks> sfxTracks{ };
    size_t nextTrack = 0;
    int nowMusic = -1, pendingTrack = -1;
    bool musicMuted = false, paused = false;
    std::string appPath, commonPath;

    ~Impl()
    {
#ifdef __EMSCRIPTEN__
        if (mixer) watchAudioFocus(nullptr);
#endif
    }

    MIX_Audio* loadMusic(int number) const;
    void playEffect(std::span<AudioHandle> bank, std::string_view prefix, int number);
};

AudioPlayer::AudioPlayer() = default;
AudioPlayer::~AudioPlayer() = default;

int AudioPlayer::currentMusic() const { return impl_ ? impl_->nowMusic : -1; }

MIX_Audio* AudioPlayer::Impl::loadMusic(int number) const
{
    auto path = appPath + "music/" + std::to_string(number) + ".mp3";
    if (filefunc::fileExist(path)) { return MIX_LoadAudio(nullptr, path.c_str(), false); }
    path = appPath + "music/" + std::to_string(number) + ".mid";
    if (!filefunc::fileExist(path)) { return nullptr; }
    auto io = SDL_IOFromFile(path.c_str(), "rb");
    if (!io) { return nullptr; }
    auto properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, io);
    SDL_SetBooleanProperty(properties, MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN, true);
    SDL_SetStringProperty(properties, MIX_PROP_AUDIO_DECODER_STRING, "fluidsynth");
    auto soundfont = appPath + "music/mid.sf2";
    if (!filefunc::fileExist(soundfont)) soundfont = commonPath + "music/mid.sf2";
    SDL_SetStringProperty(properties, "SDL_mixer.decoder.fluidsynth.soundfont_path", soundfont.c_str());
    auto synthProperties = SDL_CreateProperties();
    SDL_SetNumberProperty(synthProperties, "synth.lock-memory", 0);
    SDL_SetNumberProperty(properties, "SDL_mixer.decoder.fluidsynth.props", synthProperties);
    auto audio = MIX_LoadAudioWithProperties(properties);
    SDL_DestroyProperties(synthProperties);
    SDL_DestroyProperties(properties);
    return audio;
}

void AudioPlayer::initialize(std::string appPath, std::string commonPath)
{
    impl_.reset();
    impl_ = std::make_unique<Impl>();
    if (!impl_->session.initialized) return;
    impl_->appPath = std::move(appPath);
    impl_->commonPath = std::move(commonPath);
    const SDL_AudioSpec spec{ SDL_AUDIO_S16, 2, sampleRate };
    impl_->mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!impl_->mixer) return;
#ifdef __EMSCRIPTEN__
    watchAudioFocus(impl_->mixer);
#endif
    impl_->musicTrack = MIX_CreateTrack(impl_->mixer);
    for (auto& track : impl_->sfxTracks) track = MIX_CreateTrack(impl_->mixer);
}

void AudioPlayer::setVolume(int music, int sound)
{
    if (!impl_) return;
    impl_->musicMuted = music <= 0;
    if (impl_->musicTrack) MIX_SetTrackGain(impl_->musicTrack, music / 100.0f);
    for (auto* track : impl_->sfxTracks)
        if (track) MIX_SetTrackGain(track, sound / 100.0f);
}

void AudioPlayer::playMusic(int number)
{
    if (!impl_ || !impl_->musicTrack || size_t(number) >= impl_->music.size()) return;
    impl_->pendingTrack = number;
    poll();
}

void AudioPlayer::poll()
{
    if (!impl_ || impl_->pendingTrack < 0 || impl_->paused || impl_->musicMuted) return;
    const int number = impl_->pendingTrack;
#ifdef __EMSCRIPTEN__
    if (!webMusicReady(number)) return;
#endif
    impl_->pendingTrack = -1;
    auto& clip = impl_->music[number];
    if (!clip) clip = impl_->loadMusic(number);
    if (!clip) return;

    auto* track = impl_->musicTrack;
    // Reattaching a MIDI clip rebuilds the synth and reloads its soundfont.
    if (MIX_GetTrackAudio(track) != clip.get() && !MIX_SetTrackAudio(track, clip)) return;
    const auto options = SDL_CreateProperties();
    SDL_SetNumberProperty(options, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, fadeInMs);
    SDL_SetNumberProperty(options, MIX_PROP_PLAY_LOOPS_NUMBER, loopForever);
    if (MIX_PlayTrack(track, options)) impl_->nowMusic = number;
    SDL_DestroyProperties(options);
}

void AudioPlayer::stopMusic()
{
    if (!impl_) return;
    impl_->pendingTrack = -1;
    impl_->nowMusic = -1;
    if (impl_->musicTrack) MIX_StopTrack(impl_->musicTrack, 0);
}

void AudioPlayer::pauseMusic()
{
    if (!impl_) return;
    impl_->paused = true;
    if (impl_->nowMusic >= 0) MIX_PauseTrack(impl_->musicTrack);
}

void AudioPlayer::resumeMusic()
{
    if (!impl_ || !impl_->paused) return;
    impl_->paused = false;
    if (impl_->nowMusic >= 0) MIX_ResumeTrack(impl_->musicTrack);
    poll();
}

void AudioPlayer::Impl::playEffect(std::span<AudioHandle> bank, std::string_view prefix, int number)
{
    if (!mixer || size_t(number) >= bank.size()) return;
    auto& clip = bank[number];
    if (!clip)
    {
        const auto path = std::format("{}sound/{}{:02d}.wav", appPath, prefix, number);
        clip = MIX_LoadAudio(nullptr, path.c_str(), false);
        if (!clip) return;
    }
    auto* track = sfxTracks[nextTrack];
    nextTrack = (nextTrack + 1) % sfxTracks.size();
    if (track && MIX_SetTrackAudio(track, clip)) MIX_PlayTrack(track, 0);
}

void AudioPlayer::playSound(int number)
{
    if (impl_) impl_->playEffect(impl_->effects, "e", number);
}

void AudioPlayer::playAttackSound(int number)
{
    if (impl_) impl_->playEffect(impl_->attacks, "atk", number);
}

}    // namespace kysppc
