#include "web_lease_bootstrap_fixture.hpp"
#include <cstdio>
using namespace web_lease_fixture;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(false)
int main(){
    const Identity expected{"example.synthetic-web","index.html","generation-a"};
    Session unverified(expected);CHECK(!unverified.Spawned(9,false));CHECK(!unverified.Release());CHECK(!unverified.AbortBeforeSpawn());CHECK(unverified.Exited(9));CHECK(unverified.Release());
    Session spawnFailed(expected);CHECK(spawnFailed.AbortBeforeSpawn());CHECK(spawnFailed.Release());
    Session stoppedBeforeSpawn(expected);stoppedBeforeSpawn.Stop();CHECK(stoppedBeforeSpawn.Release());
    Session s(expected);CHECK(!s.Release());CHECK(s.Spawned(10,true));
    CHECK(!s.Ready(expected,10));CHECK(s.Bootstrap(expected));CHECK(!s.Release());CHECK(s.Ready(expected,10));
    s.Stop();CHECK(!s.Release());CHECK(!s.Exited(11));CHECK(s.Exited(10));CHECK(s.Release());CHECK(!s.Release());
    Session wrong(expected);CHECK(wrong.Spawned(20,true));CHECK(!wrong.Bootstrap({"example.wrong","index.html","generation-a"}));
    CHECK(!wrong.Ready(expected,20));CHECK(!wrong.Release());CHECK(wrong.Exited(20));CHECK(wrong.Release());
    Session length(expected);CHECK(length.Spawned(30,true));CHECK(!length.Bootstrap({std::string(129,'a'),"index.html","generation-a"}));CHECK(length.Exited(30));CHECK(length.Release());
    Session stale(expected);CHECK(stale.Spawned(40,true));CHECK(stale.Bootstrap(expected));CHECK(!stale.Ready(expected,41));CHECK(!stale.Release());CHECK(stale.Exited(40));CHECK(stale.Release());
    Session eof(expected);CHECK(eof.Spawned(50,true));eof.Stop();CHECK(!eof.Bootstrap(expected));CHECK(!eof.Release());CHECK(eof.Exited(50));CHECK(eof.Release());
    Session badEntry(expected);CHECK(badEntry.Spawned(60,true));CHECK(!badEntry.Bootstrap({expected.id,"../index.html",expected.generation}));CHECK(badEntry.Exited(60));CHECK(badEntry.Release());
    std::puts("PASS synthetic lease bootstrap state and release gates");return 0;
}
