#include "wave.h"
#include "model_path.h"
#include "server.h"
#include "auxiliary.h"
#include "chunk_policy.h"
#include <transcribe.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using Strings = std::vector<std::string>;
std::string stage = "arguments";
std::string quote(const std::string &s) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else
            out += char(c);
    }
    return out + "\"";
}
std::string safe(const char *s) { return s ? s : ""; }
std::string array(const Strings &a) {
    std::string s = "[";
    bool first = true;
    for (const auto &t : a) {
        if (!first)
            s += ",";
        first = false;
        s += quote(t);
    }
    return s + "]";
}
const char *flag(bool x) { return x ? "true" : "false"; }
void check(transcribe_status s) {
    if (s != TRANSCRIBE_OK)
        throw std::runtime_error(transcribe_status_string(s));
}
void step(const char *s) {
    stage = s;
    std::cerr << "{\"phase\":" << quote(stage) << "}\n";
}
struct Options {
    bool json = false, probe = false, devices = false, translate = false, live = false, pcmStdin = false,
         serve = false;
    std::string model, input, vadModel, langidModel, vadBackend = "auto", language = "auto", backend = "cpu";
    int threads = 0, device = -1, langidSeconds=5;
    bool langidWhenNeeded=false, longForm=true;
    Strings words, hintWords, allowedLanguages;
};
int number(const std::string &v, int lo, int hi) {
    if (v.empty() || v.size() > 4 || v.find_first_not_of("0123456789") != v.npos)
        throw std::runtime_error("Expected an unsigned integer option");
    int i = std::stoi(v);
    if (i < lo || i > hi)
        throw std::runtime_error("Numeric option is outside allowed range");
    return i;
}
Options parse(const Strings &a) {
    Options o;
    for (std::size_t i = 1; i < a.size(); ++i) {
        const auto &k = a[i];
        auto val = [&]() -> const std::string & {
            if (i + 1 == a.size())
                throw std::runtime_error("Missing option value");
            return a[++i];
        };
        if (k == "--model")
            o.model = val();
        else if (k == "--input")
            o.input = val();
        else if (k == "--language")
            o.language = val();
        else if (k == "--backend")
            o.backend = val();
        else if (k == "--threads")
            o.threads = number(val(), 1, 64);
        else if (k == "--device")
            o.device = number(val(), 0, 1023);
        else if (k == "--vad-backend")
            o.vadBackend = val();
        else if (k == "--vad-model")
            o.vadModel = val();
        else if(k=="--langid-seconds")o.langidSeconds=number(val(),2,30);
        else if(k=="--langid-when-needed")o.langidWhenNeeded=true;
        else if(k=="--no-long-form")o.longForm=false;
        else if (k == "--langid-model")
            o.langidModel = val();
        else if (k == "--allow-language")
            o.allowedLanguages.push_back(val());
        else if (k == "--word")
            o.words.push_back(val());
        else if (k == "--hint-word")
            o.hintWords.push_back(val());
        else if (k == "--json")
            o.json = true;
        else if (k == "--probe")
            o.probe = true;
        else if (k == "--serve")
            o.serve = true;
        else if (k == "--live")
            o.live = true;
        else if (k == "--pcm-stdin")
            o.pcmStdin = true;
        else if (k == "--devices")
            o.devices = true;
        else if (k == "--translate")
            o.translate = true;
        else
            throw std::runtime_error("Unknown worker option");
    }
    if(o.vadBackend=="auto")o.vadBackend=o.vadModel.empty()?"none":"silero";
    if(o.vadBackend!="none" && o.vadBackend!="earshot" && o.vadBackend!="silero")throw std::runtime_error("Unknown VAD backend");
    if((o.vadBackend=="none")!=o.vadModel.empty())throw std::runtime_error("Selected VAD backend requires its own portable model; none accepts no model");
    if (o.live && !o.langidModel.empty())
        throw std::runtime_error("Auxiliary offline models are not used in native streaming mode");
    if (!o.allowedLanguages.empty() && o.langidModel.empty())
        throw std::runtime_error("A language allow-list requires a local detector");
    if (!o.langidModel.empty() && o.language != "auto" && !o.language.empty())
        throw std::runtime_error("A fixed language conflicts with automatic language detection");
    if (o.backend != "cpu" && o.backend != "auto" && o.backend != "gpu")
        throw std::runtime_error("Expected backend cpu, auto or gpu");
    if (!o.devices && !std::filesystem::u8path(o.model).is_absolute())
        throw std::runtime_error("Model path must be absolute");
    if ((o.live && o.pcmStdin) || ((o.live || o.pcmStdin) && !o.input.empty()))
        throw std::runtime_error("Select only one audio input");
    if (o.serve && (o.probe || o.live || o.devices || o.pcmStdin || !o.input.empty()))
        throw std::runtime_error("Server mode does not accept an initial audio source or listing operation");
    if (!o.devices && !o.probe && !o.serve && !o.live && !o.pcmStdin &&
        !std::filesystem::u8path(o.input).is_absolute())
        throw std::runtime_error("Audio path must be absolute");
    return o;
}
using Model = std::unique_ptr<transcribe_model, decltype(&transcribe_model_free)>;
using Session = std::unique_ptr<transcribe_session, decltype(&transcribe_session_free)>;
bool gpu(const transcribe_device_info &d) {
    return d.device_type == TRANSCRIBE_DEVICE_TYPE_GPU || d.device_type == TRANSCRIBE_DEVICE_TYPE_IGPU;
}
transcribe_device_info deviceInfo(int i) {
    auto dev = transcribe_device_get(i);
    if (!dev)
        throw std::runtime_error("Selected device is unavailable");
    transcribe_device_info d;
    transcribe_device_info_init(&d);
    check(transcribe_device_get_info(dev, &d));
    return d;
}
int executeJob(const Options &o, const Model &m, std::istream &input, const std::string &requestId) {
    std::unique_ptr<vox::Wave> wave;
    if (!o.probe && !o.live && !o.pcmStdin) {
        stage = "audio";
        wave = std::make_unique<vox::Wave>(std::filesystem::u8path(o.input));
    }
    const auto roles = transcribe_model_roles(m.get());
    bool asr = roles & TRANSCRIBE_ROLE_ASR;
    transcribe_capabilities caps;
    transcribe_capabilities_init(&caps);
    if (asr)
        check(transcribe_model_get_capabilities(m.get(), &caps));
    Strings langs;
    for (int i = 0; i < caps.n_languages; i++)
        langs.push_back(safe(caps.languages[i]));
    bool vocab = transcribe_model_supports(m.get(), TRANSCRIBE_FEATURE_VOCABULARY);
    if (o.probe) {
        std::cout << "{\"family\":" << quote(safe(transcribe_model_arch_string(m.get())))
                  << ",\"variant\":" << quote(safe(transcribe_model_variant_string(m.get())))
                  << ",\"roles\":" << roles << ",\"asr\":" << flag(asr)
                  << ",\"languageDetect\":" << flag(caps.supports_language_detect)
                  << ",\"streaming\":" << flag(caps.supports_streaming)
                  << ",\"translate\":" << flag(caps.supports_translate) << ",\"vocabulary\":" << flag(vocab)
                  << ",\"languages\":" << array(langs) << "}\n";
        return 0;
    }
    if (!asr)
        throw std::runtime_error("The selected model does not implement speech transcription");
    if (o.translate && !caps.supports_translate)
        throw std::runtime_error("The model does not support translation");
    if (!o.words.empty() && !vocab)
        throw std::runtime_error("The model does not support vocabulary hints");
    if (caps.native_sample_rate != 16000)
        throw std::runtime_error("This model requires a sample rate other than 16 kHz");
    transcribe_session_params sp;
    transcribe_session_params_init(&sp);
    sp.n_threads = o.threads;
    transcribe_session *sr = nullptr;
    check(transcribe_session_init(m.get(), &sp, &sr));
    Session session(sr, transcribe_session_free);
    transcribe_run_params rp;
    transcribe_run_params_init(&rp);
    rp.timestamps = TRANSCRIBE_TIMESTAMPS_NONE;
    rp.task = o.translate ? TRANSCRIBE_TASK_TRANSLATE : TRANSCRIBE_TASK_TRANSCRIBE;
    if (o.translate)
        rp.target_language = "en";
    if (!o.language.empty() && o.language != "auto")
        rp.language = o.language.c_str();
    else if (!caps.supports_language_detect && langs.size() == 1)
        rp.language = langs[0].c_str();
    else if (o.langidModel.empty() && !caps.supports_language_detect && langs.size() > 1)
        throw std::runtime_error("Choose a source language for this model");
    // Record evidence separately from the final text language (translation can
    // change that language). Never turn "auto" into a detected language.
    std::string language, languageSource = "unknown";
    if (!o.language.empty() && o.language != "auto") {
        language = o.language;
        languageSource = "selected";
    } else if (langs.size() == 1 && !langs[0].empty() && langs[0] != "auto") {
        language = langs[0];
        languageSource = "single";
    }
    bool conflictingModelLanguages = false;
    auto observeModelLanguage = [&]() {
        if (conflictingModelLanguages || (languageSource != "unknown" && languageSource != "model"))
            return;
        const auto code = safe(transcribe_detected_language(session.get()));
        if (code.empty() || code == "auto" || code == "und" || code == "unknown")
            return;
        if (languageSource == "model" && language != code) {
            language.clear();
            languageSource = "unknown";
            conflictingModelLanguages = true;
        } else {
            language = code;
            languageSource = "model";
        }
    };
    auto languageFields = [&]() {
        return ",\"language\":" + quote(language) + ",\"languageSource\":" + quote(languageSource) +
               ",\"translated\":" + flag(o.translate);
    };
    std::vector<const char *> words;
    for (const auto &w : o.words)
        words.push_back(w.c_str());
    if (vocab)
        for (const auto &w : o.hintWords)
            words.push_back(w.c_str());
    rp.vocabulary = words.empty() ? nullptr : words.data();
    rp.n_vocabulary = static_cast<int32_t>(words.size());
    const bool useLid=!o.langidModel.empty()&&!(o.langidWhenNeeded&&caps.supports_language_detect);
    vox::Auxiliary auxiliary(o.vadBackend, o.vadModel, useLid?o.langidModel:std::string{}, o.threads,o.live,o.langidSeconds);
    if (o.live) {
        if (!caps.supports_streaming)
            throw std::runtime_error("This model has no native streaming mode");
        step("recognizing");
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
#endif
        transcribe_stream_params stream;
        transcribe_stream_params_init(&stream);
        check(transcribe_stream_begin(session.get(), &rp, &stream));
        // A decoder may recompute its whole tentative prefix on every feed.
        // Throttle native preview cadence to measured compute time on slow CPUs
        // instead of accumulating minutes of pending inference on short dictations.
        std::vector<unsigned char> frame(32000 * 4);
        int cadenceMs = 1000;
        bool fed=false;
        std::vector<float> samples(frame.size() / 2);
        // Carry every byte; EOF stands for "finish dictation", not cancellation.
        // The parent terminates this process to cancel a job without output.
        for (;;) {
            input.read(reinterpret_cast<char *>(frame.data()), static_cast<std::streamsize>((32 * cadenceMs / 1024) * 1024));
            const auto received = input.gcount();
            if (input.bad() || (received % 2))
                throw std::runtime_error("Invalid or interrupted PCM stream");
            if (received == 0 && !input.eof())throw std::runtime_error("Interrupted PCM stream");
            const int n = static_cast<int>(received / 2);
            for (int i = 0; i < n; ++i) {
                int s = frame[i * 2] + frame[i * 2 + 1] * 256;
                if (s >= 32768)
                    s -= 65536;
                samples[i] = s / 32768.0f;
            }
            transcribe_stream_update u;
            transcribe_stream_update_init(&u);
            const auto started = std::chrono::steady_clock::now();
            auto count=n;
            if(o.vadBackend!="none"){
                std::vector<float> speech(samples.begin(),samples.begin()+n);auxiliary.filterLive(speech,input.eof());
                if(speech.empty()){if(input.eof())break;continue;}
                count=static_cast<int>(speech.size());
                check(transcribe_stream_feed(session.get(),speech.data(),count,&u));
            }else if(count)check(transcribe_stream_feed(session.get(), samples.data(), count, &u));else break;
            fed=true;
            const int cost = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                  std::chrono::steady_clock::now() - started)
                                                  .count());
            cadenceMs = std::max(1000, std::min(4000, cost + cost / 3));
            if (u.result_changed) {
                transcribe_stream_text t;
                transcribe_stream_text_init(&t);
                check(transcribe_stream_get_text(session.get(), &t));
                std::cerr << "{\"phase\":\"preview\",\"text\":" << quote(safe(t.full_text)) << "}\n";
            }
            if (input.eof())
                break;
        }
        transcribe_stream_update u;
        transcribe_stream_update_init(&u);
        if(fed)check(transcribe_stream_finalize(session.get(), &u));else transcribe_stream_reset(session.get());
        if (fed)
            observeModelLanguage();
        std::cout << "{\"text\":" << quote(safe(transcribe_full_text(session.get())))
                  << languageFields()
                  << ",\"backend\":" << quote(safe(transcribe_model_backend(m.get()))) << "}\n";
        return 0;
    }
    transcribe_session_limits lim;
    transcribe_session_limits_init(&lim);
    check(transcribe_session_get_limits(session.get(), &lim));
    const bool nativeLongForm = transcribe_model_supports(m.get(), TRANSCRIBE_FEATURE_LONG_FORM);
    const auto policy = vox::chunkPolicy(lim.effective_max_audio_ms, nativeLongForm, caps.supports_streaming,
                                         o.longForm, o.vadBackend == "earshot");
    const auto chunk = policy.limit;
    if (!chunk)
        throw std::runtime_error("Model has no usable input window");
    Strings allowed = o.allowedLanguages;
    if (allowed.empty())
        allowed = langs;
    else if (!langs.empty()) {
        allowed.erase(std::remove_if(allowed.begin(), allowed.end(),
                                     [&](const auto &l) {
                                         return std::find(langs.begin(), langs.end(), l) == langs.end();
                                     }),
                      allowed.end());
        if (allowed.empty())
            throw std::runtime_error("No requested language supported by ASR");
    }
    step("recognizing");
    std::string output, autoLanguage;
    const std::uint64_t total = wave ? wave->remaining() : 0;
    std::uint64_t processed = 0;
#ifdef _WIN32
    if (o.pcmStdin)
        _setmode(_fileno(stdin), _O_BINARY);
#endif
    auto hasAudio = [&]() {
        return wave ? wave->remaining() != 0 : input.peek() != std::char_traits<char>::eof();
    };
    auto read = [&](std::uint64_t n) {
        if (wave)
            return wave->read(n);
        std::vector<float> v;
        v.reserve(static_cast<size_t>(n));
        std::array<unsigned char, 8192> b{};
        while (v.size() < n) {
            const auto request = std::min<std::uint64_t>(b.size() / 2, n - v.size()) * 2;
            input.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(request));
            const auto size = input.gcount();
            if (input.bad() || size % 2)
                throw std::runtime_error("Invalid or interrupted PCM stream");
            for (std::streamsize j = 0; j < size; j += 2) {
                int s = b[j] + b[j + 1] * 256;
                if (s >= 32768)
                    s -= 65536;
                v.push_back(s / 32768.0f);
            }
            if (input.eof())
                break;
        }
        return v;
    };
    // Keep bounded memory, and prefer a low-energy 10 ms boundary near the edge
    // rather than dropping or decoding the same PCM twice at a hard minute cut.
    std::vector<float> carry;
    while (!carry.empty() || hasAudio()) {
        auto pcm = read(chunk - carry.size());
        if (!carry.empty()) {
            carry.insert(carry.end(), pcm.begin(), pcm.end());
            pcm.swap(carry);
            carry.clear();
        }
        if (policy.preferPauses && pcm.size() > 32000 && hasAudio()) {
            const auto split = vox::pauseCut(pcm, policy, o.vadBackend == "earshot");
            carry.assign(pcm.begin() + split, pcm.end());
            pcm.resize(split);
        }
        const auto consumed = pcm.size();
        auxiliary.extractSpeech(pcm);
        if (!pcm.empty()) {
            if (autoLanguage.empty() && useLid) {
                autoLanguage = auxiliary.detect(pcm, allowed);
                rp.language = autoLanguage.c_str();
                language = autoLanguage;
                languageSource = "detected";
            }
            check(transcribe_run(session.get(), pcm.data(), static_cast<int>(pcm.size()), &rp));
            const auto part = safe(transcribe_full_text(session.get()));
            if (!output.empty() && !part.empty() && static_cast<unsigned char>(output.back()) < 128 &&
                static_cast<unsigned char>(part.front()) < 128 &&
                std::isalnum(static_cast<unsigned char>(output.back())) &&
                std::isalnum(static_cast<unsigned char>(part.front())))
                output += " ";
            output += part;
            observeModelLanguage();
        }
        processed += consumed;
        std::cerr << "{\"phase\":\"recognizing\",\"doneSamples\":" << processed;
        if (total)
            std::cerr << ",\"totalSamples\":" << total;
        std::cerr << "}\n";
    }
    if (input.bad() && o.pcmStdin)
        throw std::runtime_error("Incomplete or interrupted PCM frame");
    if (!processed)
        throw std::runtime_error("No PCM samples received");
    if (o.json)
        std::cout << "{" << (requestId.empty() ? std::string() : "\"id\":" + quote(requestId) + ",")
                  << "\"text\":" << quote(output) << languageFields()
                  << ",\"backend\":" << quote(safe(transcribe_model_backend(m.get()))) << "}\n";
    else
        std::cout << output << "\n";
    return 0;
}
int run(const Strings &args) {
    if (args.size() == 2 && args[1] == "--version") {
        std::cout << "VoxKeyEngine transcribe.cpp " << transcribe_version() << "\n";
        return 0;
    }
    auto o = parse(args);
    stage="model-path";
    if(!o.devices){o.model=vox::portableModel(o.model);if(!o.vadModel.empty())o.vadModel=vox::portableModel(o.vadModel);if(!o.langidModel.empty())o.langidModel=vox::portableModel(o.langidModel);}
    transcribe_log_set(nullptr, nullptr);
    stage = "devices";
    check(transcribe_init_backends_default());
    const int devs = transcribe_device_count();
    if (o.devices) {
        std::cout << "{\"devices\":[";
        for (int i = 0; i < devs; i++) {
            auto d = deviceInfo(i);
            if (i)
                std::cout << ",";
            std::cout << "{\"index\":" << i << ",\"kind\":" << quote(safe(d.kind))
                      << ",\"type\":" << quote(gpu(d) ? "gpu" : "cpu") << ",\"name\":" << quote(safe(d.name))
                      << ",\"description\":" << quote(safe(d.description)) << "}";
        }
        std::cout << "]}\n";
        return 0;
    }
    if (!std::filesystem::is_regular_file(std::filesystem::u8path(o.model)))
        throw std::runtime_error("Model is not a readable regular file");
    step("loading");
    transcribe_model_load_params lp;
    transcribe_model_load_params_init(&lp);
    lp.backend = o.backend == "cpu" ? TRANSCRIBE_BACKEND_CPU : TRANSCRIBE_BACKEND_AUTO;
    lp.metadata_only = o.probe;
    int id = o.device;
    if (id < 0 && o.backend == "gpu") {
        for (int i = 0; i < devs; i++)
            if (gpu(deviceInfo(i))) {
                id = i;
                break;
            }
        if (id < 0)
            throw std::runtime_error("No compatible GPU backend is available");
    }
    if (id >= 0) {
        const auto d = deviceInfo(id);
        if ((o.backend == "gpu" && !gpu(d)) || (o.backend == "cpu" && gpu(d)))
            throw std::runtime_error("Device conflicts with requested backend");
        lp.device = transcribe_device_get(id);
        lp.backend = TRANSCRIBE_BACKEND_AUTO;
    }
    transcribe_model *raw = nullptr;
    check(transcribe_model_load_file(o.model.c_str(), &lp, &raw));
    Model m(raw, transcribe_model_free);
    if (!o.serve)
        return executeJob(o, m, std::cin, {});
    if (!(transcribe_model_roles(m.get()) & TRANSCRIBE_ROLE_ASR))
        throw std::runtime_error("Selected server model is not an ASR model");
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    step("ready");
    vox::serve(std::cin, [&](const std::string &id, const std::string &file, bool pcm, std::istream &input) {
        try {
            Options job = o;
            job.serve = false;
            job.input = file;
            job.pcmStdin = pcm;
            job.json = true;
            if (!pcm && !std::filesystem::u8path(file).is_absolute())
                throw std::runtime_error("Audio path must be absolute");
            executeJob(job, m, input, id);
            std::cout.flush();
            stage = "ready";
        } catch (const std::exception &e) {
            std::cout << "{\"id\":" << quote(id) << ",\"error\":" << quote(e.what())
                      << ",\"phase\":" << quote(stage) << "}\n"
                      << std::flush;
            throw;
        }
    });
    return 0;
}
} // namespace
int main(int argc, char **argv) {
    try {
        Strings a;
#ifdef _WIN32
        int count = 0;
        auto p = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!p)
            throw std::runtime_error("Invalid Windows command line");
        for (int i = 0; i < count; ++i) {
            auto u = std::filesystem::path(p[i]).u8string();
            a.emplace_back(reinterpret_cast<const char *>(u.data()), u.size());
        }
        LocalFree(p);
#else
        for (int i = 0; i < argc; ++i)
            a.emplace_back(argv[i]);
#endif
        return run(a);
    } catch (const std::exception &e) {
        std::cerr << "{\"error\":" << quote(e.what()) << ",\"phase\":" << quote(stage) << "}\n";
        return 2;
    }
}
