// Commerce (agent-gta2): the peaceful economy of a city game. rules "commerce" + map "premises" (docs/commerce.md).
//
// Money is an ordinary player resource (commerce.currency). The map lists premises (a shop, an office, a garage: a
// door position, a price, a weekly rent, how busy the spot is). A player rents or buys them, opens a business of a
// type from the rules inside, borrows from the bank against what he owns. The clock is the simulation tick: a game
// day is commerce.dayMinutes of real time; every day each business books its income and running costs, every week
// rent and the loan instalment are charged. Who cannot pay rent is evicted; who misses loan payments for longer
// than the grace period loses property to the bank.
//
// Everything is driven by kCmdCommerce (param = commercePack(op, premise, value)) and validated here, so the UI,
// scripts, bots and the network use the same door. State lives in the CommerceStore world resource: hashed, saved,
// copied by rollback snapshots. Games without the block keep their checksums and save layout.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameCore;

enum class CommerceOp : uint8_t { None, Rent, Leave, Buy, Sell, Open, Close, Borrow, Repay, Hire, Fire, Manager, Purchase, Stash, Unstash, StashWeapons, TakeWeapons };
// value: business index for Open, whole currency units for Borrow / Repay, offer index for Purchase, currency units for Stash / Unstash
inline int64_t commercePack(CommerceOp op, int premise, int64_t value = 0) { return int64_t(op) | int64_t(premise & 0xFFFF) << 8 | value << 24; }

struct BusinessType {
    std::string id, name;
    std::vector<std::string> kinds;      // premises kinds it fits in (empty: any)
    Real setup, incomeDay, costDay;     // income is multiplied by the premises' traffic
    int staff = 0;                       // employees it needs to run at full income (0: the owner alone)
    Real wageWeek;                      // per employee
    Real ticket;                        // what one walk-in customer pays (default: a twentieth of incomeDay)
};

// Something sold over the counter of a kind of premises: a weapon with ammo (rules "arsenal") or a vehicle.
struct CommerceOffer {
    std::string id, name;
    std::vector<std::string> kinds;
    Real price;
    std::string weapon;                  // arsenal weapon id ("" none)
    int ammo = 0;
    int vehicle = -1;                    // unit type index (-1 none)
};

struct CommerceRules {
    bool enabled = false;
    int currency = -1;                   // resource index
    uint32_t dayTicks = 0;
    int weekDays = 7;
    Real dayMinutes = Real::fromInt(24);
    Real range = Real::fromInt(3);     // cells between the hero and the door for a deal (0: from anywhere)
    Real sellShare = Real::fromRatio(8, 10);
    Real rateWeek = Real::fromRatio(2, 100), unsecured = Real::fromInt(2000), collateralShare = Real::fromRatio(6, 10);
    int termWeeks = 20, graceWeeks = 2;
    Real managerWageWeek = Real::fromInt(400);
    Real unmanagedShare = Real::fromRatio(1, 2);   // income share of a business with no manager on a day its owner did not come by
    bool externalAccounts = false;       // "accounts": "external": slots start unbound, a server binds them (commerceBind)
    int absentDays = 0;                  // an account away for this many game days is sold out to the city (0: never)
    std::vector<std::string> storage{"flat"};        // kinds of premises with a private stash
    std::vector<BusinessType> businesses;
    std::vector<CommerceOffer> offers;
};

struct Premise {
    std::string id, kind;
    Vec3 at;                             // the door, cells
    Real price, rentWeek, traffic = Real::fromInt(1);
    uint16_t owner = 0, tenant = 0;      // account records (CommerceStore::accounts); 0: the city owns it / nobody rents it
    int16_t business = -1;               // index into rules.businesses, run by the tenant, else by the owner
    Real lastNet, total;                // what the business brought yesterday / since it opened
    bool isPublic = false;               // run by the city (a gun shop, a car dealer): not for rent or sale
    uint8_t staff = 0;                   // employees hired
    Real attendance = Real::fromInt(1);// share of today's working hours the staff was really there (the game sets it; 1 by default)
    bool manager = false;
    bool visited = false;                // the one who runs it came by today
    Real served;                        // paid by walk-in customers today
    // The stash of a home (kinds in commerce.storage): only the one who lives there reaches it, death does not touch it.
    Real stashCash;
    std::vector<int32_t> stashAmmo;      // per arsenal slot
    bool stashEmpty() const { for (int32_t n : stashAmmo) if (n > 0) return false; return stashCash <= Real{}; }
    uint16_t runBy() const { return tenant ? tenant : owner; }
};

// An account is whoever owns things: it outlives the player's seat. While its player is in the match it is bound
// to his slot and the money is his resource stock; while he is away the account keeps its property, its
// businesses go on and the money sits in `wallet`.
struct CommerceAccount {
    uint64_t id = 0;                     // outside identity (a meta account); by default the slot number
    uint8_t slot = 0;                    // the slot it is bound to, 0: its player is away
    Real wallet;                        // the money while away
    uint32_t lastSeenDay = 0;
    Real debt;
    uint8_t missed = 0;                  // weekly loan payments missed in a row
    Real dayNet, weekNet, lastWeekNet;  // business results, for the UI
    Real lastRent, lastLoanPayment, lastWages;   // what the last weekly settlement charged
    std::vector<Entity> cars;            // vehicles bought at a dealer
};

struct CommerceStore {
    std::vector<Premise> premises;       // map order
    std::vector<CommerceAccount> accounts;   // records; [0] is the city. By default record i belongs to slot i
    std::vector<uint16_t> slotRec;           // slot -> record (0: nobody is bound to the slot)
};

// Commerce as ECS (E3.3): the rules are the CommerceRules resource (present only with rules "commerce"), the state
// the CommerceStore resource; everything else is a free function. Functions that pay money, spawn cars or ask the
// hero / arsenal take GameCore directly.
CommerceRules parseCommerce(const Json& j, const std::vector<std::string>& resourceIds, uint32_t tickRate,
                            const std::vector<std::string>& typeIds = {});   // throws readable errors
void setupCommerce(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map);
const CommerceRules* commerceRules(const World& w);              // null: the game has no commerce
CommerceStore* commerceStore(Simulation& sim);                   // null: the game has no commerce
const CommerceStore* commerceStore(const World& w);
bool commerceCommand(Simulation& sim, GameCore& m, const Command& cmd);   // true: kCmdCommerce handled
void tickCommerce(Simulation& sim, GameCore& m);
void hashCommerce(Simulation& sim, Hasher& h);
void ioCommerce(Simulation& sim, Archive& a);

// The same checks the command runs. nullptr: allowed; otherwise a short reason ("too far", "not enough money"...).
const char* commerceRefusal(Simulation& sim, GameCore& m, uint8_t player, CommerceOp op, int premise, int64_t value);
bool commerceAct(Simulation& sim, GameCore& m, uint8_t player, CommerceOp op, int premise, int64_t value);   // simulation code only
// A fine (caught by the police, a hospital bill): taken from the pocket, what is missing becomes bank debt.
void commerceFine(Simulation& sim, GameCore& m, uint8_t player, Real amount);   // simulation code only
Real commerceCash(Simulation& sim, uint8_t player);
// Accounts and seats. bind: the account `id` (created when new) takes the slot: the money in its wallet becomes
// the slot's stock. false: the id is 0, the slot does not exist, or that account sits in another slot. unbind:
// the player leaves, the stock goes to the wallet, the property stays his. sellOut: everything the account owns
// or rents goes back to the city, the proceeds and the stash money to its wallet / stock, the debt is paid from
// them as far as they reach. Simulation code only (a server, a script).
bool commerceBind(Simulation& sim, uint8_t slot, uint64_t id);
void commerceUnbind(Simulation& sim, uint8_t slot);
bool commerceSellOut(Simulation& sim, GameCore& m, uint64_t id);
const CommerceAccount* commerceAccount(Simulation& sim, uint8_t player);     // the record bound to the slot, or null
const CommerceAccount* commerceAccountById(Simulation& sim, uint64_t id);
// The account as data a server keeps between runs (money, debt, the premises it owns or rents with their
// business, staff and stash). importAccount creates the record (unbound) and takes back the premises that are
// still free; false: no commerce, the id is 0, or the account is already in this simulation.
Json commerceExportAccount(Simulation& sim, uint64_t id);
bool commerceImportAccount(Simulation& sim, uint64_t id, const Json& data);
uint8_t commerceSlotOf(Simulation& sim, uint16_t record);                    // 0: the city, or its player is away
Real commerceCreditLimit(Simulation& sim, uint8_t player);   // the most the bank lets the debt grow to
int commercePremise(Simulation& sim, const std::string& id);
int commerceBusiness(const World& w, const std::string& id);
int commerceOffer(const World& w, const std::string& id);
// A walk-in customer pays the ticket of the business in these premises (the crowd near the player). What real
// customers paid during a day is taken off the day's statistical income, so both add up to the same total;
// a busy day can exceed it by half. false: no business there, or the day's cap is reached.
bool commerceVisit(Simulation& sim, GameCore& m, int premise);
Real commerceExpectedToday(const World& w, const Premise& p);   // income before costs with today's staff and supervision
uint32_t commerceDay(const Simulation& sim);                      // days since the start, 0-based

} // namespace aiverse::game
