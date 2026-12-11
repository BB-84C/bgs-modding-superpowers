#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>

namespace bgs::scene::export_profile {
// Opt-in, process-local stderr measurements. A nested phase pauses its parent,
// so these are exclusive wall times; no timing enters the package or its receipt.
enum class Phase { command, input_io, nif, geometry, cdb, material, assembly,
    scene_views, package_prepare, source_pin, texture_verify, manifest, write,
    write_flush, write_readback, texture_mip_hash, placement_validation, object_evidence,
    export_view, final_manifest, publication, count };
inline constexpr std::array names{"command_other", "input_io", "nif", "geometry", "cdb", "material", "assembly",
    "scene_views", "package_prepare", "source_pin", "texture_verify", "manifest", "write",
    "write_flush", "write_readback", "texture_mip_hash", "placement_validation", "object_evidence",
    "export_view", "final_manifest", "publication"};
static_assert(names.size()==size_t(Phase::count));
using Clock=std::chrono::steady_clock;
struct State {
    bool enabled{};
    Phase active=Phase::count;
    Clock::time_point tick{};
    std::array<Clock::duration,names.size()> elapsed{};
    std::array<size_t,names.size()> calls{};
    void cut(Clock::time_point now) noexcept {
        if(active!=Phase::count)elapsed[size_t(active)]+=now-tick;
        tick=now;
    }
};
inline thread_local State state;
class Scope {
    Phase prior=Phase::count;
    bool enabled=state.enabled;
public:
    explicit Scope(Phase phase) noexcept {
        if(!enabled)return;
        state.cut(Clock::now());prior=state.active;state.active=phase;++state.calls[size_t(phase)];
    }
    ~Scope() noexcept {
        if(enabled){state.cut(Clock::now());state.active=prior;}
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
class Command {
public:
    explicit Command(bool enabled) noexcept {
        if(!enabled)return;
        state.enabled=true;state.tick=Clock::now();state.active=Phase::command;state.calls[0]=1;
    }
    ~Command() noexcept {
        if(!state.enabled)return;
        state.cut(Clock::now());state.enabled=false;state.active=Phase::count;
        for(size_t i=0;i<names.size();++i)
            std::fprintf(stderr,"bgs_scene_profile %s %lld %zu\n",names[i],
                static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(state.elapsed[i]).count()),state.calls[i]);
    }
    Command(const Command&)=delete;
    Command& operator=(const Command&)=delete;
};
} // namespace bgs::scene::export_profile
