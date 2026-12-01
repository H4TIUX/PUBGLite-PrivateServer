#pragma once
// Passive moderation evidence. Collection never changes gameplay or imposes penalties.
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "core/WeaponBehaviorConfig.h"

namespace ogbg::watch {
using Clock=std::chrono::steady_clock;
inline std::string quote(const std::string& value) {
    std::string out="\""; static constexpr char hex[]="0123456789abcdef";
    for(unsigned char c:value) {
        if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
        else out+=char(c);
    }
    return out+'"';
}
inline std::string number(double value) {
    if(!std::isfinite(value))return "null";
    std::ostringstream s;s.imbue(std::locale::classic());s<<std::setprecision(10)<<value;return s.str();
}
inline std::string vector(const float* p,unsigned count=3) {
    std::string s="[";for(unsigned i=0;i<count;++i){if(i)s+=',';s+=number(p[i]);}return s+']';
}
struct ShotLink {
    std::uint64_t eventId=0;
    std::int64_t fireReceivedMs=-1,hitReceivedMs=-1;
    bool fireRecordQueued=false;
};
struct Fields {
    std::string text;
    Fields& raw(const std::string& key,const std::string& value){if(!text.empty())text+=',';text+=quote(key)+':'+value;return *this;}
    Fields& str(const std::string& k,const std::string& v){return raw(k,quote(v));}
    Fields& num(const std::string& k,double v){return raw(k,number(v));}
    Fields& integer(const std::string& k,std::uint64_t v){return raw(k,std::to_string(v));}
    Fields& signedInteger(const std::string& k,std::int64_t v){return raw(k,std::to_string(v));}
    Fields& boolean(const std::string& k,bool v){return raw(k,v?"true":"false");}
    Fields& link(const ShotLink& value){
        raw("fire_event_id",value.eventId?std::to_string(value.eventId):"null")
            .boolean("fire_context_found",value.eventId!=0).boolean("fire_record_enqueued",value.fireRecordQueued);
        if(value.fireReceivedMs>=0)signedInteger("fire_received_ms",value.fireReceivedMs);
        if(value.hitReceivedMs>=0)signedInteger("hit_received_ms",value.hitReceivedMs);
        return *this;
    }
    Fields& vec(const std::string& k,const float* p,unsigned n=3){return raw(k,vector(p,n));}
};
struct Config {
    std::filesystem::path directory="State/PlayerWatch";
    std::uintmax_t totalBytes=128ull*1024*1024;
    std::uintmax_t chunkBytes=16ull*1024*1024;
    std::size_t queuedBytes=4*1024*1024;
    std::uintmax_t minimumFreeBytes=128ull*1024*1024;
    bool enabled=true;
    static Config environment(){
        Config c;
        if(const auto* p=std::getenv("LITE_CPP_PLAYER_WATCH_DIR");p&&*p)c.directory=p;
        if(const auto* p=std::getenv("LITE_CPP_PLAYER_WATCH_DISABLED"))c.enabled=std::string(p)!="1";
        if(const auto* p=std::getenv("LITE_CPP_PLAYER_WATCH_MAX_MB")){
            char* end=nullptr;const auto n=std::strtoul(p,&end,10);
            if(end!=p&&!*end&&n>=8&&n<=4096)c.totalBytes=std::uintmax_t(n)*1024*1024;
        }
        return c;
    }
};
class Writer {
    struct Pending{std::string line;std::shared_ptr<std::promise<bool>> completion;};
    Config config_;
    std::string match_;
    Clock::time_point start_{};
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Pending> queue_;
    std::size_t queueBytes_=0;
    bool stopping_=false;
    std::atomic<bool> enabled_{false};
    std::thread thread_;
    std::uint64_t sequence_=0;
    std::atomic<std::uint64_t> fireIds_{0};
    std::atomic<std::uint64_t> dropped_{0},written_{0},ioErrors_{0};
    std::atomic<bool> limited_{false};
    std::ofstream stream_;
    unsigned chunk_=0;
    std::uintmax_t bytes_=0,total_=0;
    Clock::time_point diskCheck_{};
    bool openChunk(){
        if(stream_.is_open())stream_.close();
        std::ostringstream name;name<<match_<<'.'<<std::setfill('0')<<std::setw(5)<<chunk_++<<".jsonl";
        const auto path=config_.directory/name.str();
        // Never truncate pre-existing evidence when a caller reuses an ID.
        if(std::filesystem::exists(path))return false;
        stream_.open(path,std::ios::binary|std::ios::out);bytes_=0;return stream_.is_open();
    }
    bool writeLine(const std::string& line){
        std::error_code ec;
        if(Clock::now()>=diskCheck_){
            diskCheck_=Clock::now()+std::chrono::seconds(10);
            const auto space=std::filesystem::space(config_.directory,ec);
            if(ec||space.available<config_.minimumFreeBytes){limited_=true;return false;}
            // Other workers may use this evidence directory; refresh the shared usage.
            std::uintmax_t sum=0;
            for(std::filesystem::directory_iterator it(config_.directory,ec),end;!ec&&it!=end;it.increment(ec)){
                if(it->path().extension()==".jsonl"&&it->is_regular_file(ec))sum+=it->file_size(ec);
            }
            if(ec){++ioErrors_;return false;}total_=sum;
        }
        if(total_+line.size()>config_.totalBytes){limited_=true;return false;}
        if(!stream_.is_open()||bytes_+line.size()>config_.chunkBytes)if(!openChunk()){++ioErrors_;return false;}
        stream_.write(line.data(),std::streamsize(line.size()));
        if(!stream_){++ioErrors_;stream_.close();return false;}
        bytes_+=line.size();total_+=line.size();++written_;return true;
    }
    void status(bool complete=false) noexcept {
        try {
            const auto path=config_.directory/(match_+".status.json");
            const auto temporary=path.string()+".tmp";
            std::ofstream out(temporary,std::ios::binary|std::ios::trunc);
            out<<"{\"v\":1,\"match\":"<<quote(match_)<<",\"complete\":"<<(complete?"true":"false")
               <<",\"written\":"<<written_<<",\"dropped\":"<<dropped_<<",\"ioErrors\":"<<ioErrors_
               <<",\"limited\":"<<(limited_?"true":"false")<<"}\n";
            out.close();if(!out)return;
            std::error_code ec;std::filesystem::rename(temporary,path,ec);
            if(ec){std::filesystem::remove(path,ec);ec.clear();std::filesystem::rename(temporary,path,ec);}
        }catch(...){}
    }
    void run(){
        auto flushAt=Clock::now()+std::chrono::milliseconds(250);
        for(;;){
            Pending p;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait_for(lock,std::chrono::milliseconds(250),[&]{return stopping_||!queue_.empty();});
                if(queue_.empty()){
                    if(stream_.is_open()&&Clock::now()>=flushAt){stream_.flush();status();flushAt=Clock::now()+std::chrono::milliseconds(250);}
                    if(stopping_)break;
                    continue;
                }
                p=std::move(queue_.front());queue_.pop_front();queueBytes_-=p.line.size();
            }
            bool ok=false;
            try{ok=writeLine(p.line);if(p.completion&&stream_.is_open()){stream_.flush();ok=ok&&bool(stream_);}}
            catch(...){++ioErrors_;}
            if(!ok)++dropped_;
            if(p.completion)p.completion->set_value(ok);
            if(stream_.is_open()&&Clock::now()>=flushAt){stream_.flush();status();flushAt=Clock::now()+std::chrono::milliseconds(250);}
        }
        if(stream_.is_open()){stream_.flush();stream_.close();}
        status(true);
    }
public:
    ~Writer(){stop();}
    bool begin(std::string match,const Fields& metadata,const Config& config=Config::environment()){
        stop();
        if(match.empty()||match.size()>80||match.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string::npos)return false;
        config_=config;match_=std::move(match);start_=Clock::now();sequence_=0;fireIds_=0;chunk_=0;bytes_=total_=0;
        dropped_=written_=ioErrors_=0;limited_=false;stopping_=false;
        if(!config.enabled)return false;
        std::error_code error;std::filesystem::create_directories(config.directory,error);if(error){++ioErrors_;return false;}
        if(std::filesystem::exists(config.directory/(match_+".00000.jsonl"))){++ioErrors_;return false;}
        enabled_=true;
        try{thread_=std::thread([this]{run();});}catch(...){enabled_=false;++ioErrors_;return false;}
        Fields fields=metadata;fields.integer("schema",1).str("clock","server_monotonic_ms");
        emit("match",fields);
        const auto aimConfig=AimTargetConfig::environment();
        emit("rec_config",Fields().str("extension","weapon_behavior_v1")
            .integer("budget_bytes",config_.totalBytes).integer("chunk_bytes",config_.chunkBytes)
            .integer("queue_bytes",config_.queuedBytes).integer("minimum_free_bytes",config_.minimumFreeBytes)
            .str("native_budget_scope","all_jsonl_in_recording_directory")
            .raw("external_retention_policy","null").str("weapon_behavior_scope","BR human players; observers and bots excluded")
            .integer("aim_sample_min_interval_ms",34).num("aim_max_hz",1000.0/34.0)
            .integer("aim_ring_max_samples",96).integer("pre_fire_ms",750).integer("post_fire_ms",1000)
            .integer("aim_targets_interval_ms",aimConfig.intervalMs).integer("aim_targets_max",aimConfig.maxTargets)
            .num("aim_target_range_cm",aimConfig.rangeCm).num("aim_target_cone_deg",aimConfig.coneDegrees)
            .integer("aim_target_rays_per_tick",aimConfig.raysPerTick).integer("aim_target_tick_budget_ms",aimConfig.tickBudgetMs)
            .str("geometry_scope","server_static_collision_mesh_and_terrain; dynamic door leaf not modeled")
            .str("geometry_execution","one background thread; immutable pose jobs; elapsed-work credit debt after expensive rays")
            .integer("geometry_cpu_credit_window_ms",30).integer("geometry_queue_max_pending",128)
            .integer("geometry_max_queue_age_ms",500)
            .integer("flush_interval_ms",250).integer("frame_idle_ms",500).integer("frame_combat_ms",100)
            .str("sample_source","reported control view, native aim offsets and received movement; not raw mouse or rendered recoil")
            .str("correlation","match+fire_event_id; client attack and weapon instance retained")
            .str("quality","sequence gaps, global dropped/status and per-window quality/interruption markers"));
        return true;
    }
    bool emit(const std::string& type,const Fields& fields,bool durable=false){
        std::shared_ptr<std::promise<bool>> completion;
        std::future<bool> outcome;
        if(durable){completion=std::make_shared<std::promise<bool>>();outcome=completion->get_future();}
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(!enabled_||stopping_)return false;
            const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start_).count();
            const auto utc=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            std::string line="{\"v\":1,\"match\":"+quote(match_)+",\"seq\":"+std::to_string(++sequence_)+",\"t\":"+std::to_string(elapsed)+",\"utc\":"+std::to_string(utc)+",\"type\":"+quote(type);
            if(!fields.text.empty())line+=','+fields.text;
            line+="}\n";
            if(line.size()>256*1024||queueBytes_+line.size()>config_.queuedBytes){++dropped_;return false;}
            queueBytes_+=line.size();queue_.push_back({std::move(line),completion});
        }
        ready_.notify_one();
        if(!durable)return true;
        return outcome.wait_for(std::chrono::seconds(2))==std::future_status::ready&&outcome.get();
    }
    void stop(){
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;enabled_=false;}
        ready_.notify_all();if(thread_.joinable())thread_.join();
        std::lock_guard<std::mutex> lock(mutex_);queue_.clear();queueBytes_=0;
    }
    std::int64_t relativeMs(Clock::time_point when=Clock::now())const{return std::chrono::duration_cast<std::chrono::milliseconds>(when-start_).count();}
    std::uint64_t nextFireId(){return ++fireIds_;}
    bool enabled()const{return enabled_;}
    std::string match()const{return match_;}
    std::uint64_t dropped()const{return dropped_.load();}
    std::uint64_t written()const{return written_.load();}
    std::uint64_t ioErrors()const{return ioErrors_.load();}
    bool limited()const{return limited_.load();}
};
inline Writer& writer(){static Writer w;return w;}
inline bool emit(const std::string& type,const Fields& fields,bool durable=false) noexcept {try{return writer().emit(type,fields,durable);}catch(...){return false;}}
} // namespace ogbg::watch
