#pragma once
#include "core/PlayerWatch.h"
#include <algorithm>
#include <deque>

namespace ogbg::watch {
// This stores reported state, not mouse input, client rendering or a verdict.
inline bool weaponBehaviorEligible(bool battleRoyale,bool human,bool observer,bool enabled) {
    return battleRoyale && human && !observer && enabled;
}
class WeaponWindow {
public:
    static constexpr std::int64_t preMs=750,postMs=1000,minimumSampleMs=34;
    static constexpr std::size_t maximumSamples=96;
    struct Sample {std::uint64_t sequence=0;std::int64_t receivedMs=0;std::string fields;};
    struct Fire {std::uint64_t window=0;bool opened=false;std::int64_t preAvailableMs=0;};
private:
    std::deque<Sample> samples_;
    std::uint64_t nextSample_=0,lastEmitted_=0,window_=0,lastFire_=0;
    std::uint64_t enqueueFailures_=0,unrecordedSamples_=0,rejectedTimes_=0;
    std::uint64_t lastGlobalDropped_=0,sampleGaps_=0;
    std::int64_t largestGapMs_=0;
    std::int64_t until_=-1,lastSampleMs_=-1,nextQualityMs_=0;
    bool active_=false,qualityPending_=false;
    template<class Sink> bool send(const char* type,const Fields& fields,Sink& sink) {
        if(sink(type,fields))return true;
        ++enqueueFailures_;qualityPending_=true;return false;
    }
    template<class Sink> void emitSample(const Sample& sample,Sink& sink) {
        if(sample.sequence<=lastEmitted_)return;
        Fields fields;fields.text=sample.fields;
        fields.integer("window_id",window_).integer("sample_seq",sample.sequence)
            .signedInteger("sample_server_ms",sample.receivedMs);
        // Never emit a sample twice, including when successive firing windows overlap.
        lastEmitted_=sample.sequence;
        if(!send("aim_sample",fields,sink))++unrecordedSamples_;
    }
public:
    void noteExternalDrop(){++enqueueFailures_;qualityPending_=true;}
    std::size_t size()const{return samples_.size();}
    bool active()const{return active_;}
    std::uint64_t window()const{return window_;}
    std::uint64_t failedEnqueues()const{return enqueueFailures_;}
    template<class Sink> void finish(std::int64_t now,const char* reason,bool interrupted,Sink& sink) {
        if(!active_)return;
        Fields fields;fields.integer("window_id",window_).integer("last_fire_event_id",lastFire_)
            .signedInteger("window_until_ms",until_).signedInteger("finished_ms",now)
            .boolean("interrupted",interrupted).str("reason",reason)
            .signedInteger("post_context_missing_ms",interrupted?(std::max)(std::int64_t(0),until_-now):0)
            .integer("last_emitted_sample_seq",lastEmitted_)
            .integer("enqueue_failures",enqueueFailures_).integer("unrecorded_samples",unrecordedSamples_);
        send("weapon_window_end",fields,sink);active_=false;
    }
    template<class Sink> void advance(std::int64_t now,Sink& sink) {
        if(active_&&now>until_)finish(now,"post_window_elapsed",false,sink);
    }
    template<class Sink> bool sample(std::int64_t now,std::string fields,Sink& sink) {
        advance(now,sink);
        if(lastSampleMs_>=0&&now<lastSampleMs_){++rejectedTimes_;qualityPending_=true;return false;}
        if(lastSampleMs_>=0&&now-lastSampleMs_<minimumSampleMs)return false;
        if(lastSampleMs_>=0&&now-lastSampleMs_>150){qualityPending_=true;++sampleGaps_;largestGapMs_=(std::max)(largestGapMs_,now-lastSampleMs_);}
        lastSampleMs_=now;
        samples_.push_back({++nextSample_,now,std::move(fields)});
        while(!samples_.empty()&&(samples_.size()>maximumSamples||samples_.front().receivedMs<now-preMs))samples_.pop_front();
        if(active_)emitSample(samples_.back(),sink);
        return true;
    }
    template<class Sink> Fire fire(std::int64_t now,std::uint64_t fireId,Sink& sink) {
        advance(now,sink);Fire result;
        if(!active_){
            active_=true;window_=fireId;result.opened=true;
            const auto first=std::find_if(samples_.begin(),samples_.end(),[&](const auto& s){return s.receivedMs>=now-preMs;});
            const auto firstSeq=first==samples_.end()?0:first->sequence;
            const auto lastSeq=samples_.empty()?0:samples_.back().sequence;
            result.preAvailableMs=first==samples_.end()?0:(std::max)(std::int64_t(0),now-first->receivedMs);
            Fields fields;fields.integer("window_id",window_).integer("first_fire_event_id",fireId)
                .signedInteger("opened_ms",now).signedInteger("requested_pre_ms",preMs).signedInteger("post_ms",postMs)
                .signedInteger("pre_available_ms",result.preAvailableMs)
                .boolean("pre_context_incomplete",result.preAvailableMs<preMs-minimumSampleMs)
                .integer("pre_first_sample_seq",firstSeq).integer("pre_last_sample_seq",lastSeq)
                .integer("previously_emitted_through_sample_seq",lastEmitted_)
                .str("overlap_policy","reference_existing_sample_seq; never duplicate samples");
            send("weapon_window",fields,sink);
            for(auto sample=first;sample!=samples_.end();++sample)emitSample(*sample,sink);
        }
        lastFire_=fireId;until_=(std::max)(until_,now+postMs);result.window=window_;return result;
    }
    template<class Sink> void quality(std::int64_t now,std::uint64_t dropped,std::uint64_t ioErrors,bool limited,Sink& sink) {
        if(now<nextQualityMs_)return;
        if(!qualityPending_&&dropped==lastGlobalDropped_)return;
        nextQualityMs_=now+1000;
        Fields fields;fields.integer("window_id",window_).integer("enqueue_failures",enqueueFailures_)
            .integer("unrecorded_samples",unrecordedSamples_).integer("rejected_sample_times",rejectedTimes_)
            .integer("sample_gap_count",sampleGaps_).signedInteger("largest_sample_gap_ms",largestGapMs_)
            .integer("recorder_global_dropped",dropped).integer("recorder_io_errors",ioErrors)
            .boolean("recorder_limited_latched",limited).signedInteger("last_sample_ms",lastSampleMs_)
            .str("note","global recorder drops are not attributable to this player; sample timing gaps are explicit");
        if(sink("weapon_quality",fields)){qualityPending_=false;lastGlobalDropped_=dropped;}
    }
};
} // namespace ogbg::watch
