#include "recorder_audio.hpp"
#include "recording_devices.hpp"
#include <shlobj.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <cmath>
#include <deque>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace zbox::recorder {
namespace fs = std::filesystem;
using recording::Clock100ns;
using winrt::check_hresult;
using winrt::com_ptr;
namespace {
constexpr int64_t Rate = 48000, Second = 10000000;
constexpr int64_t MonoHold = 1500000, MixHold = Second;
constexpr size_t Chunk = 4096;
using Clock = int64_t;

std::wstring UniqueName() {
    GUID guid{};
    check_hresult(CoCreateGuid(&guid));
    wchar_t text[40]{};
    StringFromGUID2(guid, text, ARRAYSIZE(text));
    return std::wstring(text + 1, 36);
}

std::wstring PendingFormat(const fs::path& path) {
    const auto suffix = path.stem().extension();
    if (path.extension() != L".pcm" || (suffix != L".wav" && suffix != L".m4a")) return {};
    return suffix.wstring();
}

struct RemoveOnExit {
    fs::path path;
    ~RemoveOnExit() { if (!path.empty()) { std::error_code error; fs::remove(path, error); } }
};

void WriteWaveHeader(std::ostream& stream, uint32_t bytes) {
    auto value = [&](auto n) { stream.write(reinterpret_cast<const char*>(&n), sizeof(n)); };
    stream.write("RIFF", 4); value(uint32_t(bytes + 36));
    stream.write("WAVEfmt ", 8); value(uint32_t(16));
    value(uint16_t(1)); value(uint16_t(2)); value(uint32_t(Rate)); value(uint32_t(Rate * 4));
    value(uint16_t(4)); value(uint16_t(16)); stream.write("data", 4); value(bytes);
}

struct MediaFoundation {
    MediaFoundation() { check_hresult(MFStartup(MF_VERSION)); }
    ~MediaFoundation() { MFShutdown(); }
};

com_ptr<IMFMediaType> AudioType(const GUID& format, uint32_t bytesPerSecond) {
    com_ptr<IMFMediaType> type;
    check_hresult(MFCreateMediaType(type.put()));
    check_hresult(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
    check_hresult(type->SetGUID(MF_MT_SUBTYPE, format));
    check_hresult(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2));
    check_hresult(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(Rate)));
    check_hresult(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
    check_hresult(type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond));
    return type;
}

class AACWriter {
    MediaFoundation mf_;
    com_ptr<IMFSinkWriter> writer_;
    DWORD index_ = 0;
public:
    explicit AACWriter(const fs::path& path) {
        com_ptr<IMFAttributes> attributes;
        check_hresult(MFCreateAttributes(attributes.put(), 1));
        check_hresult(attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4));
        check_hresult(MFCreateSinkWriterFromURL(path.c_str(), nullptr, attributes.get(), writer_.put()));
        auto output = AudioType(MFAudioFormat_AAC, 24000);
        check_hresult(writer_->AddStream(output.get(), &index_));
        auto input = AudioType(MFAudioFormat_PCM, UINT32(Rate * 4));
        check_hresult(input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4));
        check_hresult(writer_->SetInputMediaType(index_, input.get(), nullptr));
        check_hresult(writer_->BeginWriting());
    }
    void Write(const int16_t* samples, size_t frames, int64_t position) {
        const DWORD size = DWORD(frames * 4);
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(MFCreateMemoryBuffer(size, buffer.put()));
        BYTE* data{};
        check_hresult(buffer->Lock(&data, nullptr, nullptr));
        memcpy(data, samples, size);
        check_hresult(buffer->Unlock());
        check_hresult(buffer->SetCurrentLength(size));
        com_ptr<IMFSample> sample;
        check_hresult(MFCreateSample(sample.put()));
        check_hresult(sample->AddBuffer(buffer.get()));
        const auto start = position * Second / Rate, end = (position + int64_t(frames)) * Second / Rate;
        check_hresult(sample->SetSampleTime(start));
        check_hresult(sample->SetSampleDuration(end - start));
        check_hresult(writer_->WriteSample(index_, sample.get()));
    }
    void Finish() { check_hresult(writer_->Finalize()); }
};

fs::path Export(const fs::path& source, const fs::path& directory) {
    const auto format = PendingFormat(source);
    const auto frames = fs::file_size(source) / (2 * sizeof(float));
    if (!frames || format.empty()) throw std::runtime_error("No audio was captured / 尚未采集到音频");
    if (format == L".wav" && frames > (UINT32_MAX - 36) / 4)
        throw std::runtime_error("Recording exceeds the WAV size limit / 录音超过 WAV 文件大小上限");
    fs::create_directories(directory);
    SYSTEMTIME time{};
    GetLocalTime(&time);
    std::wostringstream name;
    name << L"录音-" << std::setfill(L'0') << time.wYear << L'-' << std::setw(2) << time.wMonth
         << L'-' << std::setw(2) << time.wDay << L'_' << std::setw(2) << time.wHour << L'-'
         << std::setw(2) << time.wMinute << L'-' << std::setw(2) << time.wSecond << L'-' << UniqueName().substr(0, 8);
    auto output = directory / (name.str() + format);
    RemoveOnExit temp{directory / (L"." + name.str() + L".partial" + format)};
    std::ifstream input(source, std::ios::binary);
    input.exceptions(std::ios::failbit | std::ios::badbit);
    std::ofstream wave;
    std::optional<AACWriter> aac;
    if (format == L".wav") {
        wave.exceptions(std::ios::failbit | std::ios::badbit);
        wave.open(temp.path, std::ios::binary);
        WriteWaveHeader(wave, uint32_t(frames * 4));
    } else {
        aac.emplace(temp.path);
    }
    std::array<float, Chunk * 2> pcm{};
    std::array<int16_t, Chunk * 2> converted{};
    for (uintmax_t offset = 0; offset < frames;) {
        auto count = size_t(std::min<uintmax_t>(Chunk, frames - offset));
        input.read(reinterpret_cast<char*>(pcm.data()), std::streamsize(count * 2 * sizeof(float)));
        for (size_t i = 0; i < count * 2; ++i) {
            const auto value = std::isfinite(pcm[i]) ? std::clamp(pcm[i], -1.f, 1.f) : 0.f;
            converted[i] = int16_t(std::lround(value * (value < 0 ? 32768 : 32767)));
        }
        if (aac) aac->Write(converted.data(), count, int64_t(offset));
        else wave.write(reinterpret_cast<const char*>(converted.data()), std::streamsize(count * 4));
        offset += count;
    }
    input.close();
    if (aac) { aac->Finish(); aac.reset(); }
    else wave.close();
    Check(MoveFileExW(temp.path.c_str(), output.c_str(), MOVEFILE_WRITE_THROUGH), "Commit recording");
    temp.path.clear();
    return output;
}

Result Save(const fs::path& pending, const fs::path& directory, std::wstring warning = {}) {
    Result result;
    result.pending = pending;
    try {
        result.output = Export(pending, directory);
        std::error_code error;
        if (fs::remove(pending, error) || !error) result.pending.clear();
        else warning += (warning.empty() ? L"" : L"\n") + std::wstring(L"无法清理暂存文件 / Could not remove temporary audio");
        result.error = std::move(warning);
    } catch (...) {
        result.error = Wide(recording::CurrentFailure());
    }
    return result;
}

int64_t Frames(Clock time) {
    return (time * Rate + (time >= 0 ? Second / 2 : -Second / 2)) / Second;
}

class Timeline {
    struct Segment { Clock start, elapsed, end = 0; };
    std::deque<Segment> segments_;
    std::deque<std::array<float, 2>> buffer_;
    std::ostream& out_;
    const Clock hold_;
    const float gain_;
    int64_t cursor_ = 0;
    Clock total_ = 0;

    void Flush(int64_t end) {
        std::array<std::array<float, 2>, Chunk> block{};
        while (end > cursor_) {
            auto count = size_t(std::min<int64_t>(end - cursor_, Chunk));
            for (size_t i = 0; i < count; ++i) {
                block[i] = {};
                if (buffer_.empty()) continue;
                for (size_t channel = 0; channel < 2; ++channel)
                    block[i][channel] = std::clamp(buffer_.front()[channel], -1.f, 1.f);
                buffer_.pop_front();
            }
            out_.write(reinterpret_cast<const char*>(block.data()), std::streamsize(count * sizeof(block[0])));
            cursor_ += int64_t(count);
        }
        while (segments_.size() > 1 && Frames(segments_[1].elapsed) < cursor_) segments_.pop_front();
    }
public:
    Timeline(std::ostream& out, Clock start, bool mixing)
        : segments_{{start, 0}}, out_(out), hold_(mixing ? MixHold : MonoHold), gain_(mixing ? .5f : 1.f) {}
    void Pause(Clock time) {
        auto& segment = segments_.back();
        if (segment.end) return;
        segment.end = std::max(time, segment.start);
        total_ = segment.elapsed + (segment.end - segment.start);
        const auto remaining = size_t(std::max<int64_t>(0, Frames(total_) - cursor_));
        if (buffer_.size() > remaining) buffer_.resize(remaining);
    }
    void Resume(Clock time) {
        if (segments_.back().end) segments_.push_back({time, total_});
    }
    double Seconds(Clock now) const {
        const auto& segment = segments_.back();
        const auto elapsed = segment.end ? total_ : segment.elapsed + std::max<Clock>(0, now - segment.start);
        return double(elapsed) / Second;
    }
    void Advance(Clock now) {
        // Commit only audio older than the capture holdback, including tails of closed segments.
        const auto safe = now - hold_;
        int64_t limit = cursor_;
        for (const auto& segment : segments_) {
            if (segment.start >= safe) break;
            const auto end = segment.end ? std::min(segment.end, safe) : safe;
            limit = Frames(segment.elapsed + end - segment.start);
        }
        Flush(limit);
    }
    void Finish() { Flush(Frames(total_)); }
    void Add(const float* samples, UINT32 frames, Clock time) {
        if (!samples) return;
        for (const auto& segment : segments_) {
            const auto position = Frames(segment.elapsed + time - segment.start);
            const auto first = std::max<int64_t>(0, Frames(segment.elapsed) - position);
            const auto end = segment.end ? std::min<int64_t>(frames, Frames(segment.elapsed + segment.end - segment.start) - position) : frames;
            if (end <= first) continue;
            if (position + first < cursor_)
                throw std::runtime_error("Audio arrived too late to remain synchronized / 音频到达过晚，录音已中断");
            const auto limit = position + end - cursor_;
            if (limit > Rate * 2)
                throw std::runtime_error("Audio clock discontinuity / 音频时钟发生变化");
            if (size_t(limit) > buffer_.size()) buffer_.resize(size_t(limit));
            for (auto i = first; i < end; ++i) {
                auto& target = buffer_[size_t(position + i - cursor_)];
                for (size_t channel = 0; channel < 2; ++channel) {
                    const auto value = samples[size_t(i) * 2 + channel];
                    target[channel] += std::isfinite(value) ? value * gain_ : 0.f;
                }
            }
        }
    }
};

struct Source {
    recording::AudioInput input;
    bool loopback = false;
    bool seen = false;
    void Stop() noexcept { input.client->Stop(); }
    float Poll(Timeline& timeline) {
        auto* capture = input.capture.get();
        double energy = 0;
        size_t sampleCount = 0;
        UINT32 next{};
        check_hresult(capture->GetNextPacketSize(&next));
        while (next) {
            BYTE* bytes{};
            UINT32 frames{};
            DWORD flags{};
            UINT64 qpc{};
            check_hresult(capture->GetBuffer(&bytes, &frames, &flags, nullptr, &qpc));
            try {
                if (frames && (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR))
                    throw std::runtime_error("Invalid audio timestamp / 音频时间戳无效");
                // Loopback can stop delivering packets while nothing plays. Its timestamps
                // still locate later samples, and the timeline fills that gap with silence.
                if (frames && seen && !loopback && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY))
                    throw std::runtime_error("Audio capture was interrupted / 音频采集已中断");
                if (frames && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                    auto samples = reinterpret_cast<const float*>(bytes);
                    timeline.Add(samples, frames, Clock(qpc));
                    for (size_t i = 0; i < size_t(frames) * 2; ++i)
                        if (std::isfinite(samples[i])) energy += double(samples[i]) * samples[i];
                }
                sampleCount += size_t(frames) * 2;
            } catch (...) {
                capture->ReleaseBuffer(frames);
                throw;
            }
            check_hresult(capture->ReleaseBuffer(frames));
            seen |= frames != 0;
            check_hresult(capture->GetNextPacketSize(&next));
        }
        return sampleCount ? std::min(1.f, float(std::sqrt(energy / double(sampleCount)) * 4)) : 0.f;
    }
};
}

Preferences::Preferences(const std::map<std::string, std::string>& values) {
    auto get = [&](const char* key, const char* fallback) {
        const auto found = values.find(key);
        return found == values.end() ? std::string(fallback) : found->second;
    };
    source = get("source", "both");
    if (source != "mic" && source != "system") source = "both";
    microphone = get("microphone", "default");
    if (microphone.empty()) microphone = "default";
    format = get("format", "m4a") == "wav" ? "wav" : "m4a";
    afterSave = get("afterSave", "none");
    if (afterSave != "finder" && afterSave != "reminder") afterSave = "none";
    confirm = get("confirmBeforeClosing", "false") == "true";
    directory = Wide(get("saveDirectory", ""));
    if (directory.empty()) {
        PWSTR home{};
        check_hresult(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home));
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(home, CoTaskMemFree);
        directory = fs::path(home) / L"zBox" / L"audio";
    }
}

std::optional<fs::path> ChooseFolder(HWND owner, const fs::path& directory) {
    com_ptr<IFileOpenDialog> dialog;
    check_hresult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())));
    DWORD options{};
    check_hresult(dialog->GetOptions(&options));
    check_hresult(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM));
    com_ptr<IShellItem> initial;
    if (SUCCEEDED(SHCreateItemFromParsingName(directory.c_str(), nullptr, IID_PPV_ARGS(initial.put()))))
        dialog->SetFolder(initial.get());
    const auto result = dialog->Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check_hresult(result);
    com_ptr<IShellItem> item;
    check_hresult(dialog->GetResult(item.put()));
    PWSTR path{};
    check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    return fs::path(path);
}

fs::path FindPending(const fs::path& directory) {
    fs::path first;
    if (!fs::exists(directory)) return first;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (!entry.is_regular_file() || entry.is_symlink() || PendingFormat(entry.path()).empty()) continue;
        if (entry.file_size() < 2 * sizeof(float)) {
            std::error_code error;
            fs::remove(entry.path(), error);
        } else if (first.empty() || entry.path() < first) first = entry.path();
    }
    return first;
}

std::future<Result> Recover(const fs::path& pending, const fs::path& directory) {
    return std::async(std::launch::async, [pending, directory] {
        try {
            ComApartment apartment;
            return Save(pending, directory);
        } catch (...) {
            return Result{{}, pending, Wide(recording::CurrentFailure())};
        }
    });
}

struct Session::Impl {
    enum class Command { Pause, Resume, Stop };
    struct Transition { Command command; Clock time; };
    std::mutex mutex;
    std::deque<Transition> commands;
    Metrics metrics;
    bool stopRequested = false;
    std::future<Result> work;

    Impl(Preferences prefs, fs::path directory) {
        work = std::async(std::launch::async, [this, prefs = std::move(prefs), directory = std::move(directory)] {
            return Run(prefs, directory);
        });
    }
    void Push(Command command) {
        std::lock_guard lock(mutex);
        if (stopRequested) return;
        commands.push_back({command, Clock(Clock100ns())});
        stopRequested = command == Command::Stop;
    }
    Result Run(const Preferences& prefs, const fs::path& directory) {
        fs::path pending;
        bool openingMic = false;
        try {
            ComApartment apartment;
            fs::create_directories(prefs.directory);
            {
                auto probe = prefs.directory / (L".zbox-write-" + UniqueName());
                Handle file(CreateFileW(probe.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
                Check(bool(file), "Recording folder is not writable");
            }
            fs::create_directories(directory);
            std::optional<Source> mic, loopback;
            if (prefs.source != "system") {
                openingMic = true;
                mic.emplace(Source{recording::OpenAudioInput(false, prefs.microphone == "default" ? "" : prefs.microphone)});
                openingMic = false;
            }
            if (prefs.source != "mic") loopback.emplace(Source{recording::OpenAudioInput(true), true});
            { std::lock_guard lock(mutex); if (stopRequested) return {}; }
            std::ofstream stream;
            stream.exceptions(std::ios::failbit | std::ios::badbit);
            pending = directory / (UniqueName() + L"." + Wide(prefs.format) + L".pcm");
            stream.open(pending, std::ios::binary);
            const auto start = Clock(Clock100ns());
            Timeline timeline(stream, start, bool(mic && loopback));
            if (mic) {
                openingMic = true;
                check_hresult(mic->input.client->Start());
                openingMic = false;
            }
            if (loopback) check_hresult(loopback->input.client->Start());
            { std::lock_guard lock(mutex); metrics.ready = true; }
            Clock stopAt = 0;
            std::wstring warning;
            try {
                for (;;) {
                    Clock now;
                    {
                        std::lock_guard lock(mutex);
                        now = Clock(Clock100ns());
                        for (const auto& [command, time] : commands) {
                            if (command == Command::Resume) timeline.Resume(std::max(start, time));
                            else timeline.Pause(std::max(start, time));
                            if (command == Command::Stop) stopAt = std::max(start, time);
                        }
                        commands.clear();
                    }
                    const auto inputLevel = mic ? mic->Poll(timeline) : 0.f;
                    const auto outputLevel = loopback ? loopback->Poll(timeline) : 0.f;
                    timeline.Advance(now);
                    {
                        std::lock_guard lock(mutex);
                        metrics.seconds = timeline.Seconds(now);
                        metrics.level = std::max(inputLevel, outputLevel);
                    }
                    if (stopAt && now >= stopAt + (mic && loopback ? MixHold : MonoHold)) break;
                    if (!stopAt && mic && !mic->seen && now - start > Second * 3)
                        throw std::runtime_error("No microphone audio was received / 未收到麦克风音频，请检查输入设备");
                    Sleep(8);
                }
            } catch (...) {
                warning = Wide(recording::CurrentFailure());
                timeline.Pause(Clock(Clock100ns()));
            }
            if (mic) mic->Stop();
            if (loopback) loopback->Stop();
            timeline.Finish();
            stream.close();
            if (fs::file_size(pending) < 2 * sizeof(float)) {
                fs::remove(pending);
                return {{}, {}, warning.empty() ? L"尚未采集到音频 / No audio was captured" : warning};
            }
            return Save(pending, prefs.directory, std::move(warning));
        } catch (...) {
            bool denied = false;
            try { throw; } catch (const winrt::hresult_error& error) {
                denied = openingMic && error.code() == E_ACCESSDENIED;
            } catch (...) {}
            if (!pending.empty()) {
                std::error_code error;
                if (fs::file_size(pending, error) < 2 * sizeof(float) && !error) {
                    fs::remove(pending, error);
                    if (!error) pending.clear();
                }
            }
            return {{}, pending, Wide(recording::CurrentFailure()), denied};
        }
    }
};

Session::Session(Preferences prefs, const fs::path& directory) : impl_(std::make_unique<Impl>(std::move(prefs), directory)) {}
Session::~Session() { Stop(); }
void Session::Pause() { impl_->Push(Impl::Command::Pause); }
void Session::Resume() { impl_->Push(Impl::Command::Resume); }
void Session::Stop() { impl_->Push(Impl::Command::Stop); }
Metrics Session::Snapshot() { std::lock_guard lock(impl_->mutex); return impl_->metrics; }
std::optional<Result> Session::Poll() {
    if (impl_->work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return {};
    return impl_->work.get();
}
}
