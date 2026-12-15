#pragma once

#include <xaudio2.h>
#include <x3daudio.h>
#include <combaseapi.h>
#include "Vector3.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

class Sound
{
public:
    Sound() = default;
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    // COM・Media Foundationの初期化後に呼ぶ。読み込みに失敗した場合は以前の音声を保持する。
    HRESULT Load(const std::filesystem::path& filename);
    HRESULT Play(IXAudio2* xAudio2, bool loop = false);
    // 同じ役割の音声を再生し直す。低音ブーストなしで再生できた場合は S_FALSE。
    HRESULT PlayBgm(IXAudio2* xAudio2);
    HRESULT PlaySe(IXAudio2* xAudio2);

    struct SpatialSeSettings
    {
        Vector3 listenerPosition{};
        Vector3 listenerForward{0.0f, 0.0f, 1.0f};
        Vector3 listenerUp{0.0f, 1.0f, 0.0f};
        Vector3 emitterPosition{};
        float fullVolumeDistance = 12.0f;
    };
    // 出力先のマスタリングボイスは、このSoundの再生中は有効であること。
    HRESULT InitializeSpatialSe(IXAudio2MasteringVoice& output);
    bool CanSpatializeSe() const { return spatialOutput_ != nullptr; }
    // 左手座標系で指定する。nulloptで通常のチャンネル配置に戻す。
    HRESULT SetSeSpatialization(std::optional<SpatialSeSettings> settings);

    static constexpr float kMaxBassBoostDb = 12.0f;
    // loop が true なら BGM、false なら SE。再生前にも設定できる。
    HRESULT SetBassBoostDb(float gainDb, bool loop);
    float GetBassBoostDb(bool loop) const;
    void StopBgm();
    void StopSe();
    void Stop();
    void Unload();
    const WAVEFORMATEX* GetFormat() const { return format_.get(); }

private:
    struct VoiceDeleter
    {
        void operator()(IXAudio2SourceVoice* voice) const { voice->DestroyVoice(); }
    };
    using Voice = std::unique_ptr<IXAudio2SourceVoice, VoiceDeleter>;

    struct Playback
    {
        Voice voice;
        float bassBoostDb = 0.0f;
        bool hasBassEffect = false;
        std::vector<float> defaultOutputMatrix;
    };

    HRESULT StartPlayback(IXAudio2* xAudio2, bool loop, Playback& playback);
    HRESULT ApplySeSpatialization(Playback& playback, const std::optional<SpatialSeSettings>& settings);

    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format_{nullptr, &CoTaskMemFree};
    std::vector<BYTE> pcm_;
    Playback bgm_;
    Playback se_;
    IXAudio2MasteringVoice* spatialOutput_ = nullptr;
    UINT32 spatialOutputChannels_ = 0;
    X3DAUDIO_HANDLE spatialAudio_{};
    std::optional<SpatialSeSettings> spatialSe_;
};
