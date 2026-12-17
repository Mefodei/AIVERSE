#include "apps/studio-native/StudioMarkupCapture.h"
#include "apps/studio-native/StudioMarkupInspectorGate.h"
#include "apps/studio-native/StudioMarkupObjectDraft.h"
#include <cstdlib>
#include <iostream>
using namespace aiverse::studio;
using aiverse::markup::FrameKey;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"Studio MARKUP capture check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    StudioCaptureSlot slot;
    check(!slot.busy());
    auto old=slot.acquire();check(bool(old)&&slot.busy());
    check(!slot.acquire());
    // Dropping the request's own lease is not a GPU cancellation.
    auto callback=old;old.reset();check(slot.busy()&&!slot.acquire());
    {StudioCaptureSlot::Complete finished{callback};}
    check(!slot.busy());
    auto next=slot.acquire();check(bool(next)&&slot.busy());
    {StudioCaptureSlot::Complete late{callback};}
    check(slot.busy());
    {StudioCaptureSlot::Complete finished{next};}
    check(!slot.busy());
    const FrameKey key{4,12,8,4};
    check(StudioMarkupFrame::validKey(key));
    check(!StudioMarkupFrame::validKey({4,0,8,4}));
    check(!StudioMarkupFrame::validKey({4,12,4096,4096}));
    check(!StudioMarkupFrame::validKey({4,12,0,4}));
    const std::vector<std::uint8_t> bytes(8*4*4,17);
    // Model drawable acquisition: a late read request can only return the
    // next serial. Guard both the initial capture and a verified refresh.
    struct Device {
        bool readable=false;
        unsigned changes=0;
        void setScreenReadable(bool on){readable=on;++changes;}
    } device;
    struct Host {
        bool linear=false;
        bool uiReadsScreen()const{return linear;}
    } host;
    for(const auto serial:{12u,13u}) {
        const FrameKey expected{4,serial,8,4};
        StudioMarkupReadback capture(expected,40);
        {
            StudioMarkupDrawable prepared(device,host,true);
            const auto actual=device.readable?serial:serial+1;
            capture.finish(actual,8,4,bytes);
        }
        const auto received=capture.take(4,40,true);
        check(!device.readable&&received&&received->key==expected);
    }
    check(device.changes==4);
    {StudioMarkupDrawable idle(device,host,false);check(!device.readable);}
    check(device.changes==4);
    {StudioMarkupDrawable cancelled(device,host,true);check(device.readable);}
    check(!device.readable&&device.changes==6);
    {StudioMarkupDrawable handingOff(device,host,true);host.linear=true;}
    check(device.readable&&device.changes==8);
    {StudioMarkupDrawable alreadyReadable(device,host,true);check(device.readable);}
    check(device.readable&&device.changes==8);
    StudioMarkupReadback good(key,40);
    check(!good.ready()&&!good.take(4,40,true));
    good.finish(12,8,4,bytes);
    check(good.ready());
    auto frame=good.take(4,40,true);
    check(frame&&frame->key==key&&frame->tick==40&&frame->rgba==bytes);
    check(!good.take(4,40,true));
    StudioMarkupReadback staleSerial(key,40);staleSerial.finish(13,8,4,bytes);
    check(staleSerial.ready()&&!staleSerial.take(4,40,true));
    StudioMarkupReadback resize(key,40);resize.finish(12,4,8,bytes);
    check(resize.ready()&&!resize.take(4,40,true));
    StudioMarkupReadback malformed(key,40);malformed.finish(12,8,4,{});
    check(malformed.ready()&&!malformed.take(4,40,true));
    StudioMarkupReadback epoch(key,40);epoch.finish(12,8,4,bytes);
    check(!epoch.take(5,40,true));
    StudioMarkupReadback tick(key,40);tick.finish(12,8,4,bytes);
    check(!tick.take(4,41,true));
    StudioMarkupReadback resumed(key,40);resumed.finish(12,8,4,bytes);
    check(!resumed.take(4,40,false));
    StudioMarkupReadback duplicate(key,40);duplicate.finish(13,8,4,bytes);duplicate.finish(12,8,4,bytes);
    check(!duplicate.take(4,40,true));
    struct Owner {std::uint64_t world,entity;};
    const std::vector<Owner> owners{{1,(std::uint64_t(9)<<32)|7}};
    const auto alive=[](std::uint32_t i,std::uint32_t g){return i==7&&g==9;};
    check(studioMarkupOwnersCurrent(key,key,1,owners,alive));
    check(!studioMarkupOwnersCurrent({5,12,8,4},key,1,owners,alive));
    check(!studioMarkupOwnersCurrent({4,13,8,4},key,1,owners,alive));
    check(!studioMarkupOwnersCurrent({4,12,4,8},key,1,owners,alive));
    check(!studioMarkupOwnersCurrent(key,key,2,owners,alive));
    check(!studioMarkupOwnersCurrent(key,key,0,owners,alive));
    check(!studioMarkupOwnersCurrent(key,key,1,std::vector<Owner>{},alive));
    check(!studioMarkupOwnersCurrent(key,key,1,std::vector<Owner>{{1,(std::uint64_t(8)<<32)|7}},alive));
    check(!studioMarkupOwnersCurrent(key,key,1,std::vector<Owner>{{1,UINT32_MAX}},[](auto,auto){return true;}));
    check(!studioMarkupOwnersCurrent(key,key,1,std::vector<Owner>{owners[0],{2,owners[0].entity}},alive));
    StudioMarkupInspectorGate inspector(key);
    check(!inspector.offer(7,1,std::nullopt,true));
    check(!inspector.offer(7,1,true,true));
    check(!inspector.offer(7,1,false,false));
    check(!inspector.offer(7,0,false,true));
    check(!inspector.offer(UINT32_MAX,1,false,true));
    check(!inspector.offer(0,1,false,true));
    const auto ref=owners.front().entity;
    check(inspector.offer(ref,2,false,true));
    check(!inspector.offer(ref,3,false,true));
    check(inspector.permits(key,std::to_string(ref)));
    check(!inspector.permits({4,13,8,4},std::to_string(ref)));
    check(!inspector.permits({5,12,8,4},std::to_string(ref)));
    check(!inspector.permits(key,"7"));
    check(!StudioMarkupInspectorGate{}.offer(ref,1,false,true));
    for(std::uint64_t i=1;i<StudioMarkupInspectorGate::MaxCandidates;++i)
        if(!inspector.offer(i,1,false,true))std::abort();
    check(inspector.refs().size()==StudioMarkupInspectorGate::MaxCandidates);
    check(!inspector.offer(100,1,false,true));
    check(studioMarkupObjectCurrentMatches("[1,2,3]","[1,2,3]"));
    check(!studioMarkupObjectCurrentMatches("1","2"));
    check(!studioMarkupObjectCurrentMatches("",""));
    check(!studioMarkupObjectCurrentMatches(std::string(129,'1'),std::string(129,'1')));
    for(const auto* number:{"0","-0","-1.25","1000000000","0.0001","12.3456"})
        check(studioMarkupObjectDecimal(number));
    for(const auto* number:{"","-","+1","01","1e3","1.00001",".1","1.","1..2","NaN"," 1","12345678901"})
        check(!studioMarkupObjectDecimal(number));
    std::cout<<"Studio MARKUP capture: "<<count<<" checks passed\n";
}
