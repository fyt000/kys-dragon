#pragma once
#include <memory>
#include <string>

namespace kysppc
{
// The session owns one looping music track and a pool of one-shot sound tracks.
class AudioPlayer
{
public:
    AudioPlayer();
    ~AudioPlayer();
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;
    void initialize(std::string appPath, std::string soundfontPath);
    void playMusic(int track);
    void stopMusic();
    void pauseMusic();
    void resumeMusic();
    void playSound(int sound);
    void playAttackSound(int sound);
    void setVolume(int music, int sound);
    void poll();
    int currentMusic() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}    // namespace kysppc
