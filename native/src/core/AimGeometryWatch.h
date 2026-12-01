#pragma once
#include "core/AimTargetWatch.h"
#include "core/PlayerWatch.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
namespace ogbg::watch {
// Elapsed-work credit can become negative after an indivisible expensive ray. Later
// requests then explicitly skip geometry until the measured elapsed-work debt recovers.
class AimGeometryCredit {
    double credit_=0,maximum_=0;
    std::int64_t last_=0,slice_=0;
    unsigned rays_=0,maximumRays_=0;
public:
    AimGeometryCredit(unsigned milliseconds,unsigned rays,std::int64_t now)
        :credit_(milliseconds*1000.0),maximum_(milliseconds*1000.0),last_(now),slice_(now),maximumRays_(rays){}
    bool tryUse(std::int64_t now){
        if(now>last_){credit_=(std::min)(maximum_,credit_+(now-last_)*maximum_/30000.0);last_=now;}
        if(now-slice_>=30000){slice_=now;rays_=0;}
        if(credit_<=0||rays_>=maximumRays_)return false;
        ++rays_;return true;
    }
    void charge(double microseconds){credit_-=microseconds;}
    double credit()const{return credit_;}
    unsigned remaining()const{return maximumRays_-rays_;}
};
class AimGeometryWorker {
public:
    using Time=std::chrono::steady_clock::time_point;
    using Point=std::array<float,3>;
    struct Target {unsigned id=0;Point anchor{};Fields fields;};
    struct Job {
        std::string match;
        unsigned source=0;
        std::int64_t sampleMs=0;
        Time captured{};
        Point eye{};
        Fields fields;
        std::vector<Target> targets;
        std::string coverage="complete";
    };
    using Trace=std::function<bool(const Point&,const Point&)>;
    using Emit=std::function<void(const std::string&,const Fields&)>;
    static constexpr std::size_t maximumPending=128;
    static constexpr std::int64_t maximumAgeMs=500;
private:
    Trace trace_;Emit emit_;AimTargetConfig config_;
    std::mutex mutex_;std::condition_variable ready_;std::deque<Job> queue_;
    bool stopping_=false;
    std::map<std::pair<unsigned,unsigned>,std::int64_t> lastVisible_;
    std::atomic<std::uint64_t> coalesced_{0},queueDropped_{0};
    std::thread thread_;
    static std::int64_t micros(Time now){return std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();}
    void output(Job& job,std::string targets,const char* coverage,unsigned rays,Time began,double credit,unsigned remaining){
        const auto now=std::chrono::steady_clock::now();
        job.fields.str("snapshot_match",job.match).str("coverage",coverage).raw("targets","["+targets+"]")
            .boolean("geometry_threaded",true).integer("geometry_rays_used",rays)
            .signedInteger("computed_server_ms",job.sampleMs+std::chrono::duration_cast<std::chrono::milliseconds>(now-job.captured).count())
            .signedInteger("geometry_queue_age_ms",std::chrono::duration_cast<std::chrono::milliseconds>(began-job.captured).count())
            .num("geometry_work_ms",std::chrono::duration<double,std::milli>(now-began).count())
            .num("geometry_work_credit_us",credit).integer("tick_ray_budget_remaining",remaining)
            .integer("geometry_queue_coalesced_total",coalesced_.load()).integer("geometry_queue_dropped_total",queueDropped_.load());
        try{emit_(job.match,job.fields);}catch(...){}
    }
    void unavailable(Job job,const char* reason){
        std::string targets;
        for(auto& target:job.targets){auto row=target.fields;row.str("los","unmeasured_budget").raw("last_visible_ms","null");
            if(!targets.empty())targets+=',';targets+='{'+row.text+'}';}
        output(job,std::move(targets),reason,0,std::chrono::steady_clock::now(),0,0);
    }
    void process(Job job,AimGeometryCredit& credit){
        const auto began=std::chrono::steady_clock::now();
        if(std::chrono::duration_cast<std::chrono::milliseconds>(began-job.captured).count()>maximumAgeMs){unavailable(std::move(job),"work_queue_late");return;}
        for(auto it=lastVisible_.begin();it!=lastVisible_.end();){if(job.sampleMs-it->second>60000)it=lastVisible_.erase(it);else ++it;}
        std::string targets;bool incomplete=false,error=false;unsigned rays=0;
        for(auto& target:job.targets){const char* los="unavailable";
            if(job.coverage=="complete"){
                if(credit.tryUse(micros(std::chrono::steady_clock::now()))){
                    const auto start=std::chrono::steady_clock::now();++rays;
                    try{const bool clear=trace_(job.eye,target.anchor);los=clear?"clear":"blocked";
                        const auto key=std::make_pair(job.source,target.id);
                        if(clear&&(lastVisible_.count(key)||lastVisible_.size()<10000))lastVisible_[key]=job.sampleMs;
                    }catch(...){los="unavailable";error=true;}
                    credit.charge(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count());
                }else{los="unmeasured_budget";incomplete=true;}
            }
            auto row=target.fields;row.str("los",los);
            const auto last=lastVisible_.find({job.source,target.id});
            if(last!=lastVisible_.end())row.signedInteger("last_visible_ms",last->second);else row.raw("last_visible_ms","null");
            if(!targets.empty())targets+=',';targets+='{'+row.text+'}';
        }
        const char* coverage=error?"geometry_error":incomplete?"budget_exhausted":job.coverage.c_str();
        output(job,std::move(targets),coverage,rays,began,credit.credit(),credit.remaining());
    }
    void run(){
        AimGeometryCredit credit(config_.tickBudgetMs,config_.raysPerTick,micros(std::chrono::steady_clock::now()));
        for(;;){Job job;
            {std::unique_lock<std::mutex> lock(mutex_);ready_.wait(lock,[&]{return stopping_||!queue_.empty();});
                if(stopping_&&queue_.empty())return;job=std::move(queue_.front());queue_.pop_front();}
            try{process(std::move(job),credit);}catch(...){}
        }
    }
public:
    AimGeometryWorker(Trace trace,Emit emit,AimTargetConfig config={})
        :trace_(std::move(trace)),emit_(std::move(emit)),config_(config),thread_([this]{run();}){}
    ~AimGeometryWorker(){stop();}
    AimGeometryWorker(const AimGeometryWorker&)=delete;
    std::size_t pending(){std::lock_guard<std::mutex> lock(mutex_);return queue_.size();}
    void submit(Job job){
        std::optional<Job> skipped;const char* reason=nullptr;
        {std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_){skipped=std::move(job);reason="worker_stopping";}
            else{
                auto existing=std::find_if(queue_.begin(),queue_.end(),[&](const auto& old){return old.match==job.match&&old.source==job.source;});
                if(existing!=queue_.end()){skipped=std::move(*existing);*existing=std::move(job);++coalesced_;reason="superseded_by_newer_sample";}
                else{if(queue_.size()>=maximumPending){skipped=std::move(queue_.front());queue_.pop_front();++queueDropped_;reason="work_queue_full";}queue_.push_back(std::move(job));}
            }
        }
        ready_.notify_one();if(skipped)unavailable(std::move(*skipped),reason);
    }
    void stop(){
        std::deque<Job> cancelled;
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;cancelled.swap(queue_);}
        ready_.notify_all();
        for(auto& job:cancelled)unavailable(std::move(job),"match_or_worker_end");
        if(thread_.joinable())thread_.join();
    }
};
} // namespace ogbg::watch
