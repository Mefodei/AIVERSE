// Included by mechanics520_actions_tests.cpp, inside its test namespace.
// These archives were written by the preceding Workshop revision with
// commands queued through tick 160. See fixtures/mechanics520/README.md.
std::string historicalSave(const std::string& mode,uint32_t tick) {
    const auto path=std::filesystem::path(__FILE__).parent_path()/"fixtures"/"mechanics520"/
                    (mode+"-"+std::to_string(tick)+".sav");
    std::ifstream in(path,std::ios::binary);
    AIVERSE_TEST_CHECK(in);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

template<class... Fields>
std::string encoded(Fields... fields) {
    std::string data;
    Archive out(&data);
    out(fields...);
    AIVERSE_TEST_CHECK(out.ok());
    return data;
}

std::string alterSave(const std::string& bytes,const std::string& marker,const std::string& replacement) {
    const auto offset=bytes.find(marker);
    AIVERSE_TEST_CHECK(offset!=std::string::npos && marker.size()==replacement.size());
    AIVERSE_TEST_CHECK(bytes.find(marker,offset+1)==std::string::npos);
    return std::string(bytes).replace(offset,marker.size(),replacement);
}

void checkSaveRefusals(const Replay& rep,bool cow) {
    const auto bytes=historicalSave(kDeterministicSimulation?"fixed":"float",31);
    // Keep an unrelated in-flight match resident, including pending commands.
    auto live=start(rep,cow);
    for (const auto& cmd:rep.commands) live->submit(cmd);
    while (live->tick()<8) live->step();
    const auto original=live->serialize();
    const auto before=live->checksum();
    AIVERSE_TEST_CHECK(!original.empty());
    const auto reject=[&](const std::string& bad,const std::string& reason) {
        std::string error;
        AIVERSE_TEST_CHECK(!live->deserialize(bad,&error));
        AIVERSE_TEST_CHECK(error.find(reason)!=std::string::npos);
        AIVERSE_TEST_CHECK(live->tick()==8 && live->checksum()==before && live->serialize()==original);
    };
    const auto header=encoded(kSimulationSaveMagic,kDeterministicSimulation?10u:15u);
    AIVERSE_TEST_CHECK(bytes.starts_with(header));
    reject(alterSave(bytes,header,encoded(kSimulationSaveMagic,UINT32_MAX)),"save state version");
    reject(alterSave(bytes,header,encoded(kSimulationSaveMagic,9u)),"predates native ECS");
    auto corrupt=bytes;
    corrupt.back()^=1;
    reject(corrupt,"checksum");
    reject(bytes+"!","trailing bytes");
    reject(bytes.substr(0,bytes.size()-1),"truncated");
    const std::string module="project_mechanics";
    reject(alterSave(bytes,encoded(module,1u),encoded(module,2u)),"module state");

    // The Workshop had 32 component/resource schemas at v1. Target each
    // real chunk header, including the late chunks after earlier chunks decode.
    const auto schemas=live->persistentSchemas();
    AIVERSE_TEST_CHECK(schemas.size()==32);
    for (const auto& schema:schemas) {
        AIVERSE_TEST_CHECK(schema.version==1);
        const auto kind=uint8_t(schema.kind);
        const auto key=encoded(schema.id,kind,schema.version);
        for (const uint32_t version:{0u,2u})
            reject(alterSave(bytes,key,encoded(schema.id,kind,version)),
                   "unsupported schema version: "+schema.id);
        reject(alterSave(bytes,key,encoded(schema.id,uint8_t(0),schema.version)),
               "schema ID/kind mismatch: "+schema.id);
    }
    if constexpr(kDeterministicSimulation) {
        for (const uint32_t tick:{8u,13u,31u}) reject(historicalSave("float",tick),"float-mode");
    } else {
        // Recorded CHRONOS commands retain their numeric-mode tag even
        // though Float may import ordinary Fixed values from an older save.
        reject(historicalSave("fixed",31),"invalid payload: chronos.clip");
    }
    // All rejected loads must leave future command execution intact.
    while (live->tick()<rep.endTick) {
        live->step();
        AIVERSE_TEST_CHECK(live->checksum()==rep.checksums.at(live->tick()-1).second);
    }
    audit(*live);
}

void verifyHistoricalSaves(const Replay& rep,bool cow) {
    for (const uint32_t tick:{8u,13u,31u}) {
        const auto bytes=historicalSave(kDeterministicSimulation?"fixed":"float",tick);
        auto loaded=start(rep,cow);
        AIVERSE_TEST_CHECK(loaded->deserialize(bytes) && loaded->tick()==tick);
        AIVERSE_TEST_CHECK(loaded->checksum()==rep.checksums.at(tick-1).second);
        AIVERSE_TEST_CHECK(loaded->serialize()==bytes);
        const auto clips=loaded->world().countExisting<m::ChronosClip>();
        AIVERSE_TEST_CHECK(clips==(tick==31 ? 2u : 0u));
        while (loaded->tick()<rep.endTick) {
            loaded->step();
            AIVERSE_TEST_CHECK(loaded->checksum()==rep.checksums.at(loaded->tick()-1).second);
        }
        audit(*loaded);
        if constexpr(!kDeterministicSimulation) {
            if (clips) continue; // covered by checkSaveRefusals
            // Compare the converted state with
            // its own Float round trip, never with a Fixed checksum.
            auto converted=start(rep,cow);
            AIVERSE_TEST_CHECK(converted->deserialize(historicalSave("fixed",tick)));
            AIVERSE_TEST_CHECK(converted->tick()==tick);
            const auto rewritten=converted->serialize();
            AIVERSE_TEST_CHECK(rewritten.starts_with(encoded(kSimulationSaveMagic,15u)));
            auto again=start(rep,cow);
            AIVERSE_TEST_CHECK(again->deserialize(rewritten) && again->checksum()==converted->checksum());
            while (converted->tick()<rep.endTick) {
                converted->step();
                again->step();
                AIVERSE_TEST_CHECK(converted->checksum()==again->checksum());
            }
            audit(*converted);
            audit(*again);
        }
    }
    checkSaveRefusals(rep,cow);
    std::cout<<"PASS Workshop saves 3c3272df40: ticks 8/13/31 to 160, 32 schema guards, "
             <<numericModeName(kNumericMode)<<(cow?" COW":" full")<<"\n";
}
