#include "recorder_audio.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmsystem.h>
#include <winrt/base.h>
#include <cmath>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace zbox;
using winrt::check_hresult;
using winrt::com_ptr;

void Need(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void VerifyOutput(const fs::path& output, bool wave) {
    com_ptr<IMFSourceReader> reader;
    check_hresult(MFCreateSourceReaderFromURL(output.c_str(), nullptr, reader.put()));
    com_ptr<IMFMediaType> type;
    constexpr DWORD audio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    check_hresult(reader->GetNativeMediaType(audio, 0, type.put()));
    GUID subtype{};
    UINT32 rate{}, channels{}, bits{};
    check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
    check_hresult(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate));
    check_hresult(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels));
    check_hresult(type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits));
    Need(rate == 48000 && channels == 2 && bits == 16, "Expected 48 kHz stereo and 16-bit PCM input");
    Need(subtype == (wave ? MFAudioFormat_PCM : MFAudioFormat_AAC), "Unexpected output codec");
    if (wave) Need(fs::file_size(output) == 48000 * 4 + 44, "Wrong WAV frame count");
    else {
        com_ptr<IMFMediaType> decoded;
        check_hresult(MFCreateMediaType(decoded.put()));
        check_hresult(decoded->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
        check_hresult(decoded->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM));
        check_hresult(reader->SetCurrentMediaType(audio, nullptr, decoded.get()));
        DWORD flags{};
        com_ptr<IMFSample> sample;
        check_hresult(reader->ReadSample(audio, 0, nullptr, &flags, nullptr, sample.put()));
        Need(bool(sample) && !(flags & MF_SOURCE_READERF_ERROR), "AAC output did not decode");
    }
}

void VerifyLoopback(const fs::path& root, const fs::path& tone) {
    recorder::Preferences preferences({{"source", "system"}, {"format", "wav"},
                                       {"saveDirectory", Utf8((root / L"loopback").wstring())}});
    recorder::Session session(preferences, root / L"pending");
    auto checkRunning = [&] {
        if (auto result = session.Poll()) throw std::runtime_error("Loopback ended early: " + Utf8(result->error));
    };
    for (int attempt = 0; attempt < 150 && !session.Snapshot().ready; ++attempt) {
        checkRunning();
        Sleep(20);
    }
    Need(session.Snapshot().ready, "Loopback session did not start");
    auto play = [&] {
        Need(PlaySoundW(tone.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT), "Test tone did not play");
        Sleep(1200);
        checkRunning();
    };
    Sleep(1000);
    play();
    Sleep(1200);
    session.Pause();
    Sleep(200);
    const auto paused = session.Snapshot().seconds;
    Sleep(350);
    Need(session.Snapshot().seconds == paused, "Paused loopback clock advanced");
    session.Resume();
    Sleep(200);
    play();
    session.Stop();

    std::optional<recorder::Result> result;
    for (int attempt = 0; attempt < 250 && !(result = session.Poll()); ++attempt) Sleep(20);
    Need(result.has_value(), "Loopback stop did not finish");
    if (!result->error.empty()) throw std::runtime_error(Utf8(result->error));
    Need(!result->output.empty(), "Loopback did not save the recording");
    const auto frames = (fs::file_size(result->output) - 44) / 4;
    Need(frames >= 48000 * 4 && frames <= 48000 * 6, "Unexpected elapsed loopback recording length");
    std::ifstream samples(result->output, std::ios::binary);
    samples.seekg(44);
    bool beforePause = false, afterPause = false;
    const auto resumedAt = static_cast<uint64_t>(paused * 48000);
    for (uint64_t frame = 0; frame < frames; ++frame) {
        int16_t stereo[2]{};
        Need(bool(samples.read(reinterpret_cast<char*>(stereo), sizeof stereo)), "Incomplete loopback WAV");
        if (std::abs(int(stereo[0])) <= 50 && std::abs(int(stereo[1])) <= 50) continue;
        if (frame < resumedAt) beforePause = true;
        else afterPause = true;
    }
    Need(beforePause && afterPause, "Tone missing before or after the idle and paused interval");
    std::cout << "PASS two loopback tones separated by silence and pause, " << frames << " WAV frames\n";
}

int wmain(int argc, wchar_t** argv) {
    try {
        const bool loopback = argc == 3 && std::wstring_view(argv[2]) == L"--loopback";
        Need(argc == 2 || loopback, "A fixture directory is required");
        ComApartment apartment;
        const recorder::Preferences defaults(std::map<std::string,std::string>{});
        const recorder::Preferences confirm(std::map<std::string,std::string>{{"confirmBeforeClosing","true"}});
        Need(!defaults.confirm && confirm.confirm, "Recording close reminders must be opt-in");
        check_hresult(MFStartup(MF_VERSION));
        struct CleanupMF { ~CleanupMF() { MFShutdown(); } } cleanup;
        fs::path root(argv[1]);
        fs::create_directories(root);
        GUID guid{};
        check_hresult(CoCreateGuid(&guid));
        wchar_t name[40]{};
        StringFromGUID2(guid, name, ARRAYSIZE(name));
        root /= name;
        fs::create_directory(root);
        auto blocked = root / L"not-a-folder";
        std::ofstream(blocked) << "unrelated content";
        for (auto ext : {L".wav", L".m4a"}) {
            auto pending = root / (L"fixture" + std::wstring(ext) + L".pcm");
            {
                std::ofstream stream(pending, std::ios::binary);
                for (int i = 0; i < 48000; ++i) {
                    const float value = float(.3 * std::sin(6.283185307179586 * 440 * i / 48000));
                    const float stereo[] = {value, -value};
                    stream.write(reinterpret_cast<const char*>(stereo), sizeof(stereo));
                }
            }
            auto failure = recorder::Recover(pending, blocked).get();
            Need(failure.output.empty() && failure.pending == pending && fs::exists(pending), "Failed export lost the pending audio");
            auto saved = recorder::Recover(pending, root / L"output").get();
            if (!saved.error.empty()) throw std::runtime_error(Utf8(saved.error));
            Need(saved.output.extension() == ext && saved.pending.empty() && !fs::exists(pending), "Recovery did not commit and clear its source");
            VerifyOutput(saved.output, saved.output.extension() == L".wav");
            if (loopback && saved.output.extension() == L".wav") VerifyLoopback(root, saved.output);
        }
        std::cout << "PASS WAV/AAC export and failed-directory recovery\n";
        return 0;
    } catch (const winrt::hresult_error& error) {
        std::cerr << Utf8(error.message().c_str()) << " HRESULT " << std::hex << uint32_t(error.code()) << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
