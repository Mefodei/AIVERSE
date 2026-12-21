#include "aiverselib/world/SocietyForensics.h"
#include <iostream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::society;

static void check(bool result,const char* why) {
    if(!result)throw std::runtime_error(why);
}

static std::string serialize(ForensicFile file) {
    std::string bytes;
    Archive write(&bytes);
    write(file);
    check(write.ok(),"serialize");
    return bytes;
}

static void scenario(bool cow) {
    World w;
    const auto item=w.create(),owner=w.create(),thief=w.create(),suspect=w.create(),cell=w.create();
    const auto witness=w.create(),relay=w.create(),judge=w.create(),outsider=w.create(),guard=w.create();
    w.add<ForensicFile>(item);
    auto& scene=w.add<imprint::Cell>(cell);
    scene.footprint=55;
    scene.scent=9;
    scene.sampledTick=7;
    for(auto e:{witness,relay,judge,outsider,guard})w.add<Person>(e);
    w.add<Contact>(w.create(),Contact{witness,judge});
    w.add<Contact>(w.create(),Contact{witness,relay});
    w.add<Contact>(w.create(),Contact{relay,judge});
    w.add<Contact>(w.create(),Contact{guard,judge});
    w.add<Contact>(w.create(),Contact{witness,outsider});
    w.add<DisclosureScope>(outsider,DisclosureScope{0,0});
    w.enableCowSnapshots(cow);
    const CustodyEvent theft{1,7,owner,thief,thief,cell,TransferKind::Theft};
    check(recordCustody(w,item,theft) && !recordCustody(w,item,theft),"theft identity");
    auto plant=CustodyEvent{2,8,thief,suspect,thief,cell,TransferKind::Plant};
    check(!recordCustody(w,item,plant),"stale cell observation");
    auto& updated=w.get<imprint::Cell>(cell);
    updated.sampledTick=8;
    updated.footprint=1;
    auto wrong=plant;
    wrong.from=owner;
    check(!recordCustody(w,item,wrong) && recordCustody(w,item,plant),"holder continuity");
    auto file=[&]() -> const ForensicFile& {return *w.tryGetConst<ForensicFile>(item);};
    check(file().transfers[0].footprint==55 && file().transfers[1].footprint==1,
          "historical traces mutated");
    WitnessClaim claim{1,1,witness,suspect,ClaimKind::Accusation};
    check(recordClaim(w,item,claim),"false accusation");
    claim.topic=2;
    check(!recordClaim(w,item,claim),"same account with a new topic");
    claim.topic=3;
    claim.origin=guard;
    check(!recordClaim(w,item,claim),"multi-topic claim");
    check(!investigate(w,item,judge,suspect,1),"hidden facts leaked before disclosure");
    w.add<Message>(w.create(),Message{witness,1});
    check(advance(w,8) && advance(w,9),"rumor propagation");
    auto publish=[&](Entity viewer,uint64_t sequence,bool authorized,uint64_t incident=1) {
        return investigationUpdate(w,viewer,item,suspect,incident,sequence,
            [&](Entity who,Entity object,Entity accused,uint64_t id) {
                return authorized && who==viewer && object==item && accused==suspect && id==incident;
            });
    };
    const auto invisible=publish(outsider,1,true);
    const auto accusation=publish(judge,1,true);
    check(invisible.size()==11 && invisible==publish(judge,1,false) &&
          invisible==publish(judge,1,true,999) && invisible!=accusation,"existence oracle");
    check(publish(judge,0,true).empty(),"reserved sequence");
    InvestigationView view;
    check(applyInvestigationUpdate(view,accusation) && view.visible() &&
          view.counts.supportPermille()==500,"initial projection");
    check(applyInvestigationUpdate(view,publish(judge,2,false)) && !view.visible() &&
          !applyInvestigationUpdate(view,accusation) && !view.visible(),"late update after revocation");
    for(int i=0;i<5;++i) {
        auto malformed=publish(judge,3,true);
        if(i==0)malformed.pop_back();
        if(i==1)malformed.push_back(1);
        if(i==2)malformed[0]=2;
        if(i==3)malformed[9]=17;
        if(i==4){malformed[9]=9;malformed[10]=8;}
        check(!applyInvestigationUpdate(view,malformed) && !view.visible() && view.sequence==2,
              "bad view replaced latest result");
    }
    const auto initial=investigate(w,item,judge,suspect,1);
    check(initial && initial->accusations==1 && initial->supportPermille()==500 && !initial->disputed(),"retelling counted twice");
    check(!investigate(w,item,outsider,suspect,1) && !investigate(w,item,judge,thief,1),
          "private facts escaped");
    const auto snapshot=serialize(file());
    const World before=w;
    auto defend=[&] {
        check(recordClaim(w,item,{2,1,guard,suspect,ClaimKind::Alibi,2,7}),"alibi");
        const auto hidden=investigate(w,item,judge,suspect,1);
        check(hidden && !hidden->disputed(),"undisclosed alibi");
        w.add<Message>(w.create(),Message{guard,2});
        check(advance(w,10),"alibi propagation");
        check(publish(outsider,1,true)==invisible && publish(judge,1,false)==invisible,
              "private alibi changed hidden payload");
        InvestigationView reconnected;
        const auto review=publish(judge,3,true);
        check(review.size()==11 && applyInvestigationUpdate(reconnected,review) &&
              reconnected.counts.disputed() && reconnected.counts.supportPermille()==333 &&
              !applyInvestigationUpdate(reconnected,review),"reconnect or duplicate");
        const auto revised=investigate(w,item,judge,suspect,1);
        check(revised && revised->accusations==1 && revised->contradictions==1 && revised->supportPermille()==333,"alibi ignored");
        check(!investigate(w,item,outsider,suspect,1),"unrelated observer got evidence");
        check(file().transferCount==2 && file().transfers[1].event.actor==thief,
              "history changed after alibi");
        return serialize(file());
    };
    const auto final=defend();
    w=before;
    check(defend()==final,"snapshot replay");
    w=before;
    auto& restored=w.get<ForensicFile>(item);
    restored={};
    Archive read(snapshot);
    read(restored);
    check(read.ok() && !read.remaining() && defend()==final,"archive replay");
    for(int i=0;i<3;++i) {
        auto malformed=final;
        if(!i)malformed.pop_back();
        if(i==1)malformed[0]=4;
        if(i==2)malformed[1]=80;
        Archive bad(malformed);
        bad(w.get<ForensicFile>(item));
        check(!bad.ok() && serialize(file())==final,"corruption replaced file");
    }
    w.destroy(suspect);
    const auto replacement=w.create();
    check(replacement.index==suspect.index && !investigate(w,item,judge,replacement,1),
          "recycled suspect inherited accusation");
    w.destroy(cell);
    check(!recordCustody(w,item,{3,11,suspect,thief,thief,cell,TransferKind::Theft}),
          "stale transfer");
}

int main() {
    scenario(false);
    scenario(true);
    std::cout<<"PASS FORENSICS custody, IMPRINT, disclosure, private projection, revocation, reconnect, rumor, alibi, archive and COW replay\n";
}
