#pragma once

#include <exception>
#include <utility>

namespace bgs::scene::managed {
struct PostCreateAdmission {
    bool admitted = false;
    bool failure_reporting_completed = false;
    std::exception_ptr failure;
    std::exception_ptr reporting_failure;
};

// Pure control-flow seam shared by probe and Godot admission. Reporting failure
// cannot turn failed admission into permission to enter a retained-exit wait.
template<class Admit, class ReportFailure>
PostCreateAdmission admit_created_child(Admit&& admit, ReportFailure&& report_failure) noexcept {
    try {
        std::forward<Admit>(admit)();
        return {true, false, {}, {}};
    } catch (...) {
        const auto failure = std::current_exception();
        try {
            std::forward<ReportFailure>(report_failure)(failure);
            return {false, true, failure, {}};
        } catch (...) {
            return {false, false, failure, std::current_exception()};
        }
    }
}
} // namespace bgs::scene::managed
