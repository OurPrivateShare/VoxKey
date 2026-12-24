#include "auxiliary.h"
#include "model_path.h"
#include <deque>
#include <transcribe.h>
#include <transcribe/vad.h>
#include <transcribe/langid.h>
#include <algorithm>
#ifdef VOXKEY_EARSHOT
#include "earshot.h"
#include <array>
#include <deque>
#endif
#include <filesystem>
#include <stdexcept>
namespace {
void check(transcribe_status s) {
    if (s != TRANSCRIBE_OK)
        throw std::runtime_error(transcribe_status_string(s));
}
using Model = std::unique_ptr<transcribe_model, decltype(&transcribe_model_free)>;
Model load(const std::string &name, unsigned role) {
    if (!std::filesystem::u8path(name).is_absolute() ||
        !std::filesystem::is_regular_file(std::filesystem::u8path(name)))
        throw std::runtime_error("Auxiliary model requires an absolute path to a readable local file");
    transcribe_model_load_params p;
    transcribe_model_load_params_init(&p);
    p.backend = TRANSCRIBE_BACKEND_CPU;
    transcribe_model *raw = nullptr;
    check(transcribe_model_load_file(name.c_str(), &p, &raw));
    Model m(raw, transcribe_model_free);
    if (!(transcribe_model_roles(m.get()) & role))
        throw std::runtime_error("Auxiliary model has the wrong role");
    return m;
}
} // namespace
namespace vox {
struct Auxiliary::Impl {
#ifdef VOXKEY_EARSHOT
    std::unique_ptr<earshot::Detector> ears;
#endif
    struct Frame{std::vector<float> samples;bool emitted=false;};
    std::deque<Frame> pre;std::vector<float> pending;
    int onset=0,hanging=0,tail=29,prefill=29,needOnset=4,frameSamples=256,lidSeconds=5;
    int64_t judged=0;bool voiced=false;
    void configure(int frame,bool live){
        frameSamples=frame;
        auto ceilFrames=[frame](int ms){return (16*ms+frame-1)/frame;};
        prefill=ceilFrames(450);needOnset=ceilFrames(60);tail=ceilFrames(live?1650:450);
    }
    void smooth(const float *first,int n,bool speech,std::vector<float>& out){
        pre.push_back({std::vector<float>(first,first+n),false});
        if(pre.size()>static_cast<size_t>(prefill+1))pre.pop_front();
        auto emit=[&](Frame& f){if(!f.emitted){out.insert(out.end(),f.samples.begin(),f.samples.end());f.emitted=true;}};
        if(!voiced&&speech){
            if(++onset>=needOnset){voiced=true;onset=0;hanging=tail;for(auto &f:pre)emit(f);}
        }else if(voiced&&speech){hanging=tail;emit(pre.back());}
        else if(voiced){if(hanging>0){--hanging;emit(pre.back());}else voiced=false;}
        else onset=0;
    }
    Model vadModel{nullptr, transcribe_model_free}, lidModel{nullptr, transcribe_model_free};
    std::unique_ptr<transcribe_vad_session, decltype(&transcribe_vad_session_free)> vad{
        nullptr, transcribe_vad_session_free};
    std::unique_ptr<transcribe_langid_session, decltype(&transcribe_langid_session_free)> lid{
        nullptr, transcribe_langid_session_free};
    transcribe_langid_info info{};
};
Auxiliary::Auxiliary(const std::string &backend,const std::string &vad, const std::string &lid, int threads,bool live,int langidSeconds)
    : d_(std::make_unique<Impl>()) {
    d_->lidSeconds=langidSeconds;
    if(backend=="earshot"){
#ifdef VOXKEY_EARSHOT
        d_->ears=std::make_unique<earshot::Detector>(portableModel(vad));d_->configure(256,live);
#else
        throw std::runtime_error("Earshot VAD was not compiled into this worker");
#endif
    }
    if (backend=="silero") {
        d_->vadModel = load(portableModel(vad), TRANSCRIBE_ROLE_VAD);
        transcribe_vad_info info;transcribe_vad_info_init(&info);check(transcribe_vad_get_info(d_->vadModel.get(),&info));
        if(info.sample_rate!=16000 || info.frame_samples<=0 || info.frame_samples>16000)throw std::runtime_error("Unsupported VAD frame format");
        d_->configure(info.frame_samples,live);
        transcribe_vad_session_params p;
        transcribe_vad_session_params_init(&p);
        p.n_threads = threads;
        transcribe_vad_session *raw = nullptr;
        check(transcribe_vad_session_init(d_->vadModel.get(), &p, &raw));
        d_->vad.reset(raw);
    }
    if (!lid.empty()) {
        d_->lidModel = load(portableModel(lid), TRANSCRIBE_ROLE_LANGID);
        transcribe_langid_session_params p;
        transcribe_langid_session_params_init(&p);
        p.n_threads = threads;
        transcribe_langid_session *raw = nullptr;
        check(transcribe_langid_session_init(d_->lidModel.get(), &p, &raw));
        d_->lid.reset(raw);
        transcribe_langid_info_init(&d_->info);
        check(transcribe_langid_get_info(d_->lidModel.get(), &d_->info));
    }
}
Auxiliary::~Auxiliary() = default;
void Auxiliary::extractSpeech(std::vector<float> &pcm) {
#ifdef VOXKEY_EARSHOT
    if(d_->ears){
        std::vector<float> retained;retained.reserve(pcm.size());
        for(std::size_t i=0;i<pcm.size();i+=256){
            std::array<float,256> fr{};auto n=std::min<std::size_t>(256,pcm.size()-i);
            std::copy_n(pcm.data()+i,n,fr.data());d_->smooth(fr.data(),static_cast<int>(n),d_->ears->predict(fr.data())>=0.5f,retained);
        }pcm.swap(retained);return;
    }
#endif
    if (!d_->vad || pcm.empty())
        return;
    transcribe_vad_params p;
    transcribe_vad_params_init(&p);
    check(transcribe_vad_run(d_->vad.get(), pcm.data(), static_cast<int>(pcm.size()), &p));
    transcribe_vad_result result;
    transcribe_vad_result_init(&result);
    check(transcribe_vad_get_result(d_->vad.get(), &result));
    std::vector<float> retained;
    retained.reserve(pcm.size());
    int64_t last = 0;
    for (int i = 0; i < result.n_segments; i++) {
        transcribe_vad_segment seg;
        transcribe_vad_segment_init(&seg);
        check(transcribe_vad_get_segment(d_->vad.get(), i, &seg));
        if (seg.start_sample < 0 || seg.end_sample < seg.start_sample ||
            seg.end_sample > static_cast<int64_t>(pcm.size()))
            throw std::runtime_error("VAD returned an invalid speech interval");
        auto start = std::max(last, seg.start_sample);
        // Retain up to 250 ms of the actual intervening audio instead of putting
        // adjacent words immediately against one another or manufacturing PCM.
        if (!retained.empty())
            start = std::max(last, start - 4000);
        if (seg.end_sample > start)
            retained.insert(retained.end(), pcm.begin() + start, pcm.begin() + seg.end_sample);
        last = std::max(last, seg.end_sample);
    }
    pcm.swap(retained);
}
void Auxiliary::filterLive(std::vector<float>& pcm,bool finish){
    if(!d_->vad){extractSpeech(pcm);return;}
    std::vector<float> output;
    auto drain=[&](){
        transcribe_vad_result r;transcribe_vad_result_init(&r);check(transcribe_vad_get_result(d_->vad.get(),&r));
        auto probs=transcribe_vad_probs(d_->vad.get());std::size_t used=0;
        if(r.n_probs<0 || (r.n_probs && (!probs||r.first_frame!=d_->judged)))throw std::runtime_error("VAD probability frames out of sequence");
        for(int j=0;j<r.n_probs;j++){
            const auto count=std::min(static_cast<std::size_t>(d_->frameSamples),d_->pending.size()-used);
            if(!count)throw std::runtime_error("VAD produced a frame without audio");
            d_->smooth(d_->pending.data()+used,static_cast<int>(count),probs[j]>=0.3f,output);used+=count;++d_->judged;
        }d_->pending.erase(d_->pending.begin(),d_->pending.begin()+used);
    };
    if(!pcm.empty()){
        d_->pending.insert(d_->pending.end(),pcm.begin(),pcm.end());
        if(d_->pending.size()>16000*20)throw std::runtime_error("VAD lookahead exceeded buffer limit");
        check(transcribe_vad_stream_feed(d_->vad.get(),pcm.data(),static_cast<int>(pcm.size())));drain();
    }
    if(finish){check(transcribe_vad_stream_flush(d_->vad.get()));drain();if(!d_->pending.empty())throw std::runtime_error("VAD left unscored samples");}
    pcm.swap(output);
}
std::string Auxiliary::detect(const std::vector<float> &pcm, const std::vector<std::string> &allowed) {
    if (!d_->lid || pcm.empty())
        return {};
    auto count = std::min(static_cast<int>(pcm.size()),16000*d_->lidSeconds);
    if (count < 16 * d_->info.min_audio_ms)
        throw std::runtime_error("Audio is too short for the selected language detector");
    if (d_->info.max_audio_ms > 0)
        count = std::min(count, 16 * d_->info.max_audio_ms);
    std::vector<const char *> list;
    for (const auto &l : allowed)
        if (transcribe_langid_label_index(d_->lidModel.get(), l.c_str()) >= 0)
            list.push_back(l.c_str());
    if (!allowed.empty() && list.empty())
        throw std::runtime_error("Selected language detector and ASR have no requested language in common");
    transcribe_langid_params p;
    transcribe_langid_params_init(&p);
    p.allowed = list.empty() ? nullptr : list.data();
    p.n_allowed = static_cast<int32_t>(list.size());
    check(transcribe_langid_run(d_->lid.get(), pcm.data(), count, &p));
    transcribe_langid_result r;
    transcribe_langid_result_init(&r);
    check(transcribe_langid_get_result(d_->lid.get(), &r));
    if (r.n_candidates <= 0)
        throw std::runtime_error("No language candidate available");
    transcribe_langid_candidate c;
    transcribe_langid_candidate_init(&c);
    check(transcribe_langid_get_candidate(d_->lid.get(), 0, &c));
    if (!c.code || !*c.code)
        throw std::runtime_error("Language detector returned no language tag");
    return c.code;
}
} // namespace vox
