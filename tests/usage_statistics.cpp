#include "../src/usage_statistics.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

void Require(bool value) { if (!value) throw std::runtime_error("usage statistics check failed"); }

int Run() {
    using namespace zbox::usage;
    Timeline t({17, 9000});
    bool result = t.Open("a", 0); Require(result);
    result = t.Open("a", 1); Require(!result);
    result = t.Open("b", 3); Require(result);
    result = t.Hide("a", 5); Require(result);
    result = t.Close("b", 8); Require(result);
    result = t.Show("a", 12); Require(result);
    result = t.Close("a", 16); Require(result);
    result = t.Close("a", 16); Require(!result);
    result = t.Perform(20); Require(result);
    result = t.Open("old", 19); Require(!result);
    auto buckets = t.Series({0, 5, 10, 15, 20, 25}, 20);
    Require(buckets[0].opens == 2 && buckets[0].duration == 5);
    Require(buckets[1].opens == 0 && buckets[1].duration == 3);
    Require(buckets[2].duration == 3 && buckets[3].duration == 1);
    Require(buckets[4].opens == 1 && buckets[4].duration == 0);
    Require(t.Legacy().opens == 17 && t.Legacy().windowMilliseconds == 9000);
    Timeline live; result = live.Open("one", 10); Require(result);
    auto first = live.Series({0, 100}, 20); Require(first[0].duration == 10);
    auto second = live.Series({0, 100}, 25); Require(second[0].duration == 15);
    result = live.Hide("one", 30); Require(result);
    result = live.Close("one", 35); Require(result);
    auto closed = live.Series({0, 100}, 35); Require(closed[0].duration == 20);
    bool rejected = false;
    try { (void)live.Series({0, 0}, 35); } catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);
    Timeline extreme; auto minimum=std::numeric_limits<Millis>::min(), maximum=std::numeric_limits<Millis>::max();
    result=extreme.Open("extreme",minimum); Require(result);
    result=extreme.Close("extreme",maximum); Require(result);
    rejected=false; try { (void)extreme.Series({minimum,maximum},maximum); } catch (const std::overflow_error&) { rejected=true; }
    Require(rejected);
    Timeline limited;
    for (std::size_t i=0;i<MaxUsageEvents;++i) { result=limited.Perform(static_cast<Millis>(i)); Require(result); }
    result=limited.Perform(static_cast<Millis>(MaxUsageEvents)); Require(!result);
    std::vector<Millis> tooMany(MaxUsageBoundaries+1); for (std::size_t i=0;i<tooMany.size();++i) tooMany[i]=static_cast<Millis>(i);
    rejected=false; try { (void)limited.Series(tooMany,static_cast<Millis>(MaxUsageEvents)); } catch (const std::invalid_argument&) { rejected=true; }
    Require(rejected);
    Timeline windows; for (std::size_t i=0;i<MaxUsageWindows;++i) { result=windows.Open(std::to_string(i),static_cast<Millis>(i)); Require(result); }
    result=windows.Open("overflow",static_cast<Millis>(MaxUsageWindows)); Require(!result);
    Timeline intervals; result=intervals.Open("x",0); Require(result);
    for (std::size_t i=0;i<MaxUsageEvents;++i) {
        result=intervals.Hide("x",static_cast<Millis>(2*i+1)); Require(result);
        if (i+1<MaxUsageEvents) { result=intervals.Show("x",static_cast<Millis>(2*i+2)); Require(result); }
    }
    result=intervals.Show("x",static_cast<Millis>(2*MaxUsageEvents)); Require(!result);
    result=intervals.Close("x",static_cast<Millis>(2*MaxUsageEvents)); Require(result);
    return 0;
}
int main() { try { return Run(); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } }
