#include "post_create.hpp"
#include "launch_support.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

using namespace bgs::scene::managed;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void post_create_cases() {
    constexpr std::array stages{"identity", "job", "created_receipt", "resume"};
    unsigned negative_cases = 0;
    for (const auto* prefix : {"environment", "child"}) {
        for (size_t fail_at = 0; fail_at < stages.size(); ++fail_at) {
            for (int report_fault = 0; report_fault < 3; ++report_fault) {
                std::vector<std::string> attempted;
                unsigned reports = 0, wait_route = 0;
                const auto outcome = admit_created_child([&] {
                    for (size_t i = 0; i < stages.size(); ++i) {
                        attempted.emplace_back(stages[i]);
                        if (i == fail_at) throw std::runtime_error(std::string(prefix) + ":" + stages[i]);
                    }
                }, [&](std::exception_ptr original) {
                    ++reports;
                    check(original != nullptr, "original failure lost");
                    if (report_fault == 1) throw std::runtime_error("failure receipt publication failed");
                    if (report_fault == 2) throw 42;
                });
                if (outcome.admitted) ++wait_route; // Pure route check, no OS wait.
                check(!outcome.admitted && wait_route == 0, "failed admission reached wait route");
                check(attempted.size() == fail_at + 1, "continued admission after failure");
                check(reports == 1, "report retried or omitted");
                check(outcome.failure_reporting_completed == (report_fault == 0), "wrong reporting outcome");
                check(bool(outcome.reporting_failure) == (report_fault != 0), "report exception lost");
                try { std::rethrow_exception(outcome.failure); }
                catch (const std::runtime_error& e) {
                    check(std::string(e.what()) == std::string(prefix) + ":" + stages[fail_at], "original failure replaced");
                }
                ++negative_cases;
            }
        }
        unsigned admitted = 0, reports = 0, wait_route = 0;
        const auto normal = admit_created_child([&] { ++admitted; }, [&](std::exception_ptr) { ++reports; });
        if (normal.admitted) ++wait_route;
        check(normal.admitted && admitted == 1 && reports == 0 && wait_route == 1, "normal admission changed");
        check(!normal.failure && !normal.reporting_failure, "invented normal failure");
    }
    const auto nonstandard = admit_created_child([] { throw 7; }, [](std::exception_ptr) { throw 8; });
    check(!nonstandard.admitted && !nonstandard.failure_reporting_completed, "nonstandard exceptions escaped");
    check(nonstandard.failure && nonstandard.reporting_failure, "nonstandard failure evidence missing");
    check(negative_cases == 24, "negative matrix incomplete");
}
struct AttributeConsumer {
    const uintptr_t* retained = nullptr;
    std::size_t bytes = 0;
    void register_value(const uintptr_t* value, std::size_t size) { retained = value; bytes = size; }
};
struct AttributeOwner {
    StdioHandleList<uintptr_t> handles;
    AttributeOwner(AttributeConsumer& consumer) : handles(101, 202, 303) {
        consumer.register_value(handles.data(), handles.byte_size());
    }
};
bool is_owner_backed(AttributeOwner& owner, const AttributeConsumer& consumer) {
    return consumer.retained == owner.handles.data() && consumer.bytes == owner.handles.byte_size();
}
void storage_and_error_cases() {
    static_assert(!std::is_copy_constructible_v<StdioHandleList<uintptr_t>>);
    static_assert(!std::is_move_constructible_v<StdioHandleList<uintptr_t>>);
    AttributeConsumer consumer;
    AttributeOwner owner(consumer);
    check(is_owner_backed(owner, consumer), "constructor returned a non-owned buffer");
    check(consumer.bytes == 3 * sizeof(uintptr_t), "not exactly three handles");
    check(consumer.retained[0] == 101 && consumer.retained[1] == 202 && consumer.retained[2] == 303, "stored values changed");
    const uintptr_t local_like_storage[]{101, 202, 303};
    consumer.register_value(local_like_storage, sizeof(local_like_storage));
    check(!is_owner_backed(owner, consumer), "wrong-owner counterexample accepted");
    consumer.register_value(owner.handles.data(), owner.handles.byte_size());
    check(is_owner_backed(owner, consumer), "restored owner binding failed");
    for (const auto error : {uint32_t(0), uint32_t(12345), UINT32_MAX}) {
        std::vector<int> calls;
        auto thread_error = error;
        const auto result = capture_creation([&] { calls.push_back(1); return false; },
            [&] { calls.push_back(2); return thread_error; });
        thread_error = 999; // Simulated later diagnostic clobber.
        check((calls == std::vector<int>{1, 2}), "last-error was not captured immediately");
        check(!result.created && result.error == error, "saved error changed");
    }
    const auto success = capture_creation([] { return true; }, []() -> uint32_t {
        throw std::runtime_error("must not read stale last error after success");
    });
    check(success.created && success.error == 0, "success capture failed");
}
int main() {
    try {
        post_create_cases(); storage_and_error_cases();
        std::cout << "27 post-create combinations plus stdio-storage/last-error cases passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
