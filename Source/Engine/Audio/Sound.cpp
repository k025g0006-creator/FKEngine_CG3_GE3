#include "Sound.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl.h>
#include <xapofx.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>

namespace
{
using Microsoft::WRL::ComPtr;
using WaveFormat = std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)>;
constexpr auto kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr auto kFirstAudioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
constexpr float kBassCenterHz = 80.0f;
constexpr UINT32 kMaxSpatialOutputChannels = 32; // スピーカーマスクのビット数

bool IsFinite(const Vector3& vector)
{
    return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
}

X3DAUDIO_VECTOR ToAudioVector(const Vector3& vector)
{
    return {vector.x, vector.y, vector.z};
}

HRESULT ApplyBassBoost(IXAudio2SourceVoice& voice, UINT32 channels, float gainDb, bool& hasEffect)
{
    if (gainDb == 0.0f)
    {
        if (!hasEffect)
        { 
            return S_OK; 
        }
        const HRESULT result = voice.SetEffectChain(nullptr);
        if (SUCCEEDED(result)) 
        { 
            hasEffect = false;
        }
        return result;
    }

    const bool attach = !hasEffect;
    if (attach)
    {
        ComPtr<IUnknown> effect;
        HRESULT result = CreateFX(__uuidof(FXEQ), effect.GetAddressOf());
        if (FAILED(result)) 
        { 
            return result;
        }
        XAUDIO2_EFFECT_DESCRIPTOR descriptor{effect.Get(), TRUE, channels};
        const XAUDIO2_EFFECT_CHAIN chain{1, &descriptor};
        result = voice.SetEffectChain(&chain);
        if (FAILED(result)) 
        { 
            return result; 
        }
        hasEffect = true;
    }

    const FXEQ_PARAMETERS parameters{
        kBassCenterHz, std::pow(10.0f, gainDb / 20.0f), FXEQ_DEFAULT_BANDWIDTH,
        FXEQ_DEFAULT_FREQUENCY_CENTER_1, FXEQ_DEFAULT_GAIN, FXEQ_DEFAULT_BANDWIDTH,
        FXEQ_DEFAULT_FREQUENCY_CENTER_2, FXEQ_DEFAULT_GAIN, FXEQ_DEFAULT_BANDWIDTH,
        FXEQ_DEFAULT_FREQUENCY_CENTER_3, FXEQ_DEFAULT_GAIN, FXEQ_DEFAULT_BANDWIDTH
    };
    const HRESULT result = voice.SetEffectParameters(0, &parameters, sizeof(parameters));
    if (FAILED(result) && attach && SUCCEEDED(voice.SetEffectChain(nullptr)))
    {
        hasEffect = false; 
    }
    return result;
}

HRESULT ConfigureAudioStream(IMFSourceReader& reader)
{
    HRESULT result = reader.SetStreamSelection(kAllStreams, FALSE);
    if (FAILED(result)) 
    { 
        return result; 
    }
    result = reader.SetStreamSelection(kFirstAudioStream, TRUE);
    if (FAILED(result))
    { 
        return result;
    }

    ComPtr<IMFMediaType> nativeType;
    result = reader.GetNativeMediaType(kFirstAudioStream, 0, &nativeType);
    if (FAILED(result)) 
    { 
        return result; 
    }
    GUID subtype{};
    result = nativeType->GetGUID(MF_MT_SUBTYPE, &subtype);
    if (FAILED(result)) 
    { 
        return result; 
    }

    if (subtype == MFAudioFormat_PCM || subtype == MFAudioFormat_Float)
    {
        return reader.SetCurrentMediaType(kFirstAudioStream, nullptr, nativeType.Get());
    }

    ComPtr<IMFMediaType> decodedType;
    result = MFCreateMediaType(&decodedType);
    if (FAILED(result)) 
    { 
        return result; 
    }
    result = decodedType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    if (FAILED(result)) 
    { 
        return result; 
    }

    // 圧縮音声はデコーダーが対応する場合に32-bit floatで受け取る。
    for (const auto& outputSubtype : {MFAudioFormat_Float, MFAudioFormat_PCM})
    {
        result = decodedType->SetGUID(MF_MT_SUBTYPE, outputSubtype);
        if (FAILED(result)) 
        { 
            return result;
        }
        result = reader.SetCurrentMediaType(kFirstAudioStream, nullptr, decodedType.Get());
        if (SUCCEEDED(result))
        { 
            return result;
        }
    }
    return result;
}

HRESULT ReadWaveFormat(IMFSourceReader& reader, WaveFormat& format)
{
    ComPtr<IMFMediaType> mediaType;
    HRESULT result = reader.GetCurrentMediaType(kFirstAudioStream, &mediaType);
    if (FAILED(result)) 
    { 
        return result; 
    }

    WAVEFORMATEX* wave = nullptr;
    UINT32 formatSize = 0;
    result = MFCreateWaveFormatExFromMFMediaType(mediaType.Get(), &wave, &formatSize, MFWaveFormatExConvertFlag_Normal);
    if (FAILED(result))
    {
        return result;
    }
    format.reset(wave);
    if (formatSize < sizeof(WAVEFORMATEX) || wave->nBlockAlign == 0 ||
        formatSize - sizeof(WAVEFORMATEX) < wave->cbSize)
    {
        return MF_E_INVALIDMEDIATYPE;
    }
    return S_OK;
}

HRESULT AppendSample(IMFSample& sample, std::vector<BYTE>& pcm)
{
    ComPtr<IMFMediaBuffer> buffer;
    HRESULT result = sample.ConvertToContiguousBuffer(&buffer);
    if (FAILED(result)) 
    { 
        return result; 
    }
    DWORD length = 0;
    result = buffer->GetCurrentLength(&length);
    if (FAILED(result) || length == 0) 
    { 
        return result;
    }
    const auto offset = pcm.size();
    if (length > XAUDIO2_MAX_BUFFER_BYTES - offset) 
    { 
        return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
    }
    try
    {
        pcm.resize(offset + length);
    } catch (const std::bad_alloc&)
    {
        return E_OUTOFMEMORY;
    }

    BYTE* data = nullptr;
    result = buffer->Lock(&data, nullptr, nullptr);
    if (FAILED(result))
    { 
        return result;
    }
    std::memcpy(pcm.data() + offset, data, length);
    return buffer->Unlock();
}
}

HRESULT Sound::Load(const std::filesystem::path& filename)
{
    if (filename.empty())
    { 
        return E_INVALIDARG;
    }
    ComPtr<IMFSourceReader> reader;
    HRESULT result = MFCreateSourceReaderFromURL(filename.c_str(), nullptr, &reader);
    if (FAILED(result))
    { 
        return result;
    }
    result = ConfigureAudioStream(*reader.Get());
    if (FAILED(result)) 
    { 
        return result; 
    }

    WaveFormat format{nullptr, &CoTaskMemFree};
    result = ReadWaveFormat(*reader.Get(), format);
    if (FAILED(result))
    { 
        return result;
    }

    std::vector<BYTE> pcm;
    DWORD flags = 0;
    do
    {
        ComPtr<IMFSample> sample;
        result = reader->ReadSample(kFirstAudioStream, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(result)) 
        {
            return result;
        }
        if (flags & MF_SOURCE_READERF_ERROR)
        {
            return E_FAIL;
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
        {
            if (!pcm.empty())
            { 
                return MF_E_INVALIDMEDIATYPE;
            }
            result = ReadWaveFormat(*reader.Get(), format);
            if (FAILED(result))
            { 
                return result;
            }
        }
        if (sample)
        {
            result = AppendSample(*sample.Get(), pcm);
            if (FAILED(result))
            {
                return result;
            }
        }
    } while (!(flags & MF_SOURCE_READERF_ENDOFSTREAM));

    if (pcm.empty() || pcm.size() % format->nBlockAlign != 0)
    { 
        return MF_E_INVALIDMEDIATYPE;
    }
    Stop();
    pcm_ = std::move(pcm);
    format_ = std::move(format);
    return S_OK;
}

HRESULT Sound::Play(IXAudio2* xAudio2, bool loop)
{
    const HRESULT result = loop ? PlayBgm(xAudio2) : PlaySe(xAudio2);
    if (SUCCEEDED(result))
    {
        if (loop)
        { 
            StopSe();
        }
        else
        { 
            StopBgm();
        }
    }
    return result;
}

HRESULT Sound::PlayBgm(IXAudio2* xAudio2)
{
    return StartPlayback(xAudio2, true, bgm_);
}

HRESULT Sound::PlaySe(IXAudio2* xAudio2)
{
    return StartPlayback(xAudio2, false, se_);
}

HRESULT Sound::InitializeSpatialSe(IXAudio2MasteringVoice& output)
{
    if (spatialOutput_ || se_.voice) { return MF_E_INVALIDREQUEST; }
    DWORD speakerMask = 0;
    const HRESULT maskResult = output.GetChannelMask(&speakerMask);
    if (FAILED(maskResult)) { return maskResult; }

    XAUDIO2_VOICE_DETAILS details{};
    output.GetVoiceDetails(&details);
    if (details.InputChannels == 0 || details.InputChannels != static_cast<UINT32>(std::popcount(speakerMask))) {
        return E_NOTIMPL;
    }
    const HRESULT result = X3DAudioInitialize(speakerMask, X3DAUDIO_SPEED_OF_SOUND, spatialAudio_);
    if (SUCCEEDED(result)) {
        spatialOutput_ = &output;
        spatialOutputChannels_ = details.InputChannels;
    }
    return result;
}

HRESULT Sound::SetSeSpatialization(std::optional<SpatialSeSettings> settings)
{
    if (settings) {
        if (!CanSpatializeSe()) { return MF_E_NOT_INITIALIZED; }
        constexpr float orientationTolerance = 0.001f;
        const auto& forward = settings->listenerForward;
        const auto& up = settings->listenerUp;
        if (!IsFinite(settings->listenerPosition) || !IsFinite(settings->emitterPosition) ||
            !IsFinite(forward) || !IsFinite(up) ||
            std::abs(Vector3::Dot(forward, forward) - 1.0f) > orientationTolerance ||
            std::abs(Vector3::Dot(up, up) - 1.0f) > orientationTolerance ||
            std::abs(Vector3::Dot(forward, up)) > orientationTolerance ||
            !std::isfinite(settings->fullVolumeDistance) || settings->fullVolumeDistance <= 0.0f) {
            return E_INVALIDARG;
        }
    }
    if (se_.voice) {
        XAUDIO2_VOICE_STATE state{};
        se_.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued != 0) {
            const HRESULT result = ApplySeSpatialization(se_, settings);
            if (FAILED(result)) { return result; }
        }
    }
    spatialSe_ = settings;
    return S_OK;
}

HRESULT Sound::ApplySeSpatialization(Playback& playback, const std::optional<SpatialSeSettings>& settings)
{
    const UINT32 sourceChannels = format_->nChannels;
    if (!settings) {
        if (playback.defaultOutputMatrix.empty()) { return S_OK; }
        const HRESULT result = playback.voice->SetOutputMatrix(spatialOutput_, sourceChannels,
            spatialOutputChannels_, playback.defaultOutputMatrix.data());
        if (SUCCEEDED(result)) { playback.defaultOutputMatrix.clear(); }
        return result;
    }

    X3DAUDIO_LISTENER listener{};
    listener.Position = ToAudioVector(settings->listenerPosition);
    listener.OrientFront = ToAudioVector(settings->listenerForward);
    listener.OrientTop = ToAudioVector(settings->listenerUp);

    X3DAUDIO_EMITTER emitter{};
    emitter.Position = ToAudioVector(settings->emitterPosition);
    emitter.OrientFront = {0.0f, 0.0f, 1.0f};
    emitter.OrientTop = {0.0f, 1.0f, 0.0f};
    emitter.ChannelCount = 1;
    emitter.InnerRadius = 0.25f;
    emitter.CurveDistanceScaler = settings->fullVolumeDistance;

    std::array<float, kMaxSpatialOutputChannels> pointMatrix{};
    X3DAUDIO_DSP_SETTINGS dsp{};
    dsp.SrcChannelCount = 1;
    dsp.DstChannelCount = spatialOutputChannels_;
    dsp.pMatrixCoefficients = pointMatrix.data();
    X3DAudioCalculate(spatialAudio_, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);

    // ステレオなどの効果音も、各入力チャンネルを平均して1点の音源として扱う。
    std::array<float, static_cast<std::size_t>(XAUDIO2_MAX_AUDIO_CHANNELS) * kMaxSpatialOutputChannels> matrix;
    for (UINT32 channel = 0; channel < spatialOutputChannels_; ++channel) {
        std::fill_n(matrix.begin() + channel * sourceChannels, sourceChannels,
            pointMatrix[channel] / static_cast<float>(sourceChannels));
    }
    if (playback.defaultOutputMatrix.empty()) {
        playback.defaultOutputMatrix.resize(sourceChannels * spatialOutputChannels_);
        playback.voice->GetOutputMatrix(spatialOutput_, sourceChannels, spatialOutputChannels_,
            playback.defaultOutputMatrix.data());
    }
    return playback.voice->SetOutputMatrix(spatialOutput_, sourceChannels, spatialOutputChannels_, matrix.data());
}

HRESULT Sound::SetBassBoostDb(float gainDb, bool loop)
{
    if (!std::isfinite(gainDb) || gainDb < 0.0f || gainDb > kMaxBassBoostDb) 
    { 
        return E_INVALIDARG; 
    }
    auto& playback = loop ? bgm_ : se_;
    if (playback.voice)
    {
        const HRESULT result = ApplyBassBoost(*playback.voice, format_->nChannels, gainDb, playback.hasBassEffect);
        if (FAILED(result)) 
        { 
            return result;
        }
    }
    playback.bassBoostDb = gainDb;
    return S_OK;
}

float Sound::GetBassBoostDb(bool loop) const
{
    return (loop ? bgm_ : se_).bassBoostDb;
}

HRESULT Sound::StartPlayback(IXAudio2* xAudio2, bool loop, Playback& playback)
{
    if (!xAudio2) 
    {
        return E_POINTER;
    }
    if (pcm_.empty() || !format_)
    {
        return MF_E_INVALIDREQUEST;
    }

    IXAudio2SourceVoice* createdVoice = nullptr;
    HRESULT result = xAudio2->CreateSourceVoice(&createdVoice, format_.get());
    if (FAILED(result)) 
    { 
        return result; 
    }
    Playback nextPlayback{};
    nextPlayback.voice.reset(createdVoice);
    nextPlayback.bassBoostDb = playback.bassBoostDb;
    const HRESULT bassResult = ApplyBassBoost(*nextPlayback.voice, format_->nChannels,
        nextPlayback.bassBoostDb, nextPlayback.hasBassEffect);
    if (FAILED(bassResult) && nextPlayback.hasBassEffect)
    {
        return bassResult;
    }

    XAUDIO2_BUFFER buffer{};
    buffer.pAudioData = pcm_.data();
    buffer.AudioBytes = static_cast<UINT32>(pcm_.size());
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;
    if (!loop) {
        result = ApplySeSpatialization(nextPlayback, spatialSe_);
        if (FAILED(result)) { return result; }
    }
    result = nextPlayback.voice->SubmitSourceBuffer(&buffer);
    if (FAILED(result)) 
    { 
        return result;
    }
    result = nextPlayback.voice->Start();
    if (SUCCEEDED(result))
    {
        playback = std::move(nextPlayback);
        return FAILED(bassResult) ? S_FALSE : S_OK;
    }
    return result;
}

void Sound::StopBgm()
{
    bgm_.voice.reset();
    bgm_.hasBassEffect = false;
}

void Sound::StopSe()
{
    se_.voice.reset();
    se_.hasBassEffect = false;
    se_.defaultOutputMatrix.clear();
}

void Sound::Stop()
{
    StopSe();
    StopBgm();
}

void Sound::Unload()
{
    Stop();
    pcm_ = std::vector<BYTE>{};
    format_.reset();
}
