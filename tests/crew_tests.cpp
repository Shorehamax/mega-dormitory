#include "mega/world.hpp"
#include <functional>
#include <iostream>
#include <numeric>
using namespace mega;
static int passed = 0, failed = 0;
static void require(bool b, const char *m) {
  if (!b)
    throw std::runtime_error(m);
}
template <class F> static void rejects(F f) {
  bool b = false;
  try {
    f();
  } catch (const std::exception &) {
    b = true;
  }
  require(b, "Invalid action accepted");
}
static void test(const char *n, const std::function<void()> &fn) {
  try {
    fn();
    ++passed;
    std::cout << "PASS " << n << '\n';
  } catch (const std::exception &e) {
    ++failed;
    std::cerr << "FAIL " << n << ": " << e.what() << '\n';
  }
}
static World small() {
  Config c;
  c.population = 40;
  c.floors = 20;
  c.mode = Mode::Cheat;
  c.accidentRate = 0;
  auto w = World::generate(c);
  while (!w.events.empty())
    w.events.pop();
  w.time = 10 * 3600;
  for (auto &r : w.residents) {
    w.clockOut(r.id);
    w.leaveQueue(r.id);
    r.automatic = false;
    r.activity = Activity::Idle;
    r.route.clear();
    r.task = TaskKind::None;
    r.role = Role::Unemployed;
    r.jobSite = none;
    r.employer = none;
    r.hunger = .4f;
    r.thirst = .1f;
    r.energy = r.hygiene = r.happiness = 1;
    r.bladder = 0;
    r.personalWaste = 0;
    r.needsAt = w.time;
    r.pos = {100 + r.id * 2.f, 0, 100};
    if (r.outfit != none)
      w.items[r.outfit].cleanliness = 1;
  }
  for (auto &f : w.facilities) {
    f.queue.clear();
    f.serving.clear();
    f.staffNeeded = 0;
    f.opensAt = 0;
    f.openHours = 24;
  }
  w.crowd.clear();
  for (const auto &road : w.roads)
    w.activateRoad(road.id, false);
  return w;
}
static void place(World &w, Id id, Vec3 p) {
  auto &r = w.residents[id];
  r.pos = p;
  r.route.clear();
  ++r.routeVersion;
  r.activity = Activity::Idle;
  r.task = TaskKind::None;
  w.crowd.erase(id);
}

static Id workshop(World &w) {
  for (auto &f : w.facilities)
    if (f.kind == FacilityKind::Workshop && f.floor == 0)
      return f.id;
  throw std::runtime_error("Missing workshop");
}
static void builder(World &w, Id id, Id shop) {
  auto &r = w.residents[id];
  r.age = 30;
  w.lives[r.id].born = w.time - r.age * 31536000.;
  w.chooseJob(id, Role::Builder, shop);
  r.routine.shiftStart = 0;
  r.routine.shiftHours = 24;
  r.routine.daysOff = 0;
  r.automatic = true;
}
static Money total(const World &w) {
  Money n = 0;
  for (const auto &a : w.accounts)
    n += a.balance;
  return n;
}
static void rich(World &w) { w.pay(0, w.dormAccount, 2000000000, "test-capital"); }
static Id crew(World &w, Id shop) {
  builder(w, 2, shop);
  builder(w, 3, shop);
  Id t = w.createConstructionTeam(2, shop, 2);
  w.recruitConstructionWorker(2, t, 3);
  return t;
}
static Id renovation(World &w) {
  rich(w);
  Id f = w.nearestAt({0, 0, 0}, FacilityKind::Food);
  Id p = w.proposeProject(w.dormOwner, f, false, 200000);
  auto affected = w.projects[p].affected;
  for (Id r : affected)
    w.consentProject(p, r);
  w.fundProject(p, w.dormOwner);
  return p;
}
static void supplyRenovation(World &w, Id id, Id worker = 2) {
  const auto &p = w.projects[id];
  place(w, worker, w.facilities[p.source].pos + Vec3{0, 0, 1.6f});
  w.collectMaterials(worker, id);
  place(w, worker, w.facilities[p.facility].pos);
  w.deliverMaterials(worker, id);
}
static void attend(World &w, Id c, Id worker = 3) {
  place(w, worker, w.crewContractDestination(worker, c));
  w.beginCrewContractWork(worker, c);
}
int main() {
  test("Real helper labor is paid from the original escrow", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    supplyRenovation(w, p);
    Money before = w.accounts[w.residents[3].account].balance,
          escrow = w.accounts[w.projects[p].escrow].balance;
    double remaining = w.projects[p].remaining;
    attend(w, c);
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining < remaining, "No helper progress");
    Money wage = w.accounts[w.residents[3].account].balance - before;
    require(wage > 0 && w.accounts[w.projects[p].escrow].balance == escrow - wage,
            "Invented or unpaid helper wages");
    require(total(w) == 0, "Crew created money");
    w.validate();
  });
  test("Remote, unstaffed and off-shift work earns nothing", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    rejects([&] { w.beginCrewContractWork(3, c); });
    supplyRenovation(w, p);
    attend(w, c);
    double before = w.projects[p].remaining;
    w.residents[3].routine.shiftStart = 18;
    w.residents[3].routine.shiftHours = 1;
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining == before, "Off-shift work progressed");
    w.residents[3].routine.shiftHours = 24;
    attend(w, c);
    place(w, 3, {120, 0, 120});
    w.residents[3].activity = Activity::Working;
    w.residents[3].task = TaskKind::CrewWork;
    w.residents[3].target = c;
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining == before, "Remote work progressed");
    auto &lead = w.residents[2];
    lead.ladder = 0;
    rejects([&] { w.beginProjectWork(2, p); });
    Money escrow = w.accounts[w.projects[p].escrow].balance;
    w.workProject(p, 60);
    require(w.projects[p].remaining == before && w.accounts[w.projects[p].escrow].balance == escrow,
            "An interrupted lead worked or earned wages");
    lead.ladder = -1;
    w.validate();
  });
  test("Helpers cannot build without physically delivered materials", [] {
    auto w = small();
    rich(w);
    Id p = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    Id t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop)),
       c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    attend(w, c);
    double before = w.projects[p].remaining;
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining == before, "Unsupplied construction progressed");
    place(w, 2, w.facilities[w.projects[p].source].pos);
    w.collectMaterials(2, p);
    place(w, 2, w.facilities[w.projects[p].facility].pos);
    w.deliverMaterials(2, p);
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining < before, "Supplied crew cannot build");
    w.validate();
  });
  test("The physical lead performs final inspection and settles once", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    supplyRenovation(w, p);
    w.projects[p].remaining = 30;
    place(w, 2, {120, 0, 120});
    w.residents[2].activity = Activity::Working;
    attend(w, c);
    w.time += 60;
    w.crewContractTick();
    require(w.projects[p].remaining >= .999 && w.projects[p].state == ProjectState::Working,
            "Helpers bypassed final inspection");
    w.workProject(p, 60);
    require(w.projects[p].state == ProjectState::Working, "Remote lead completed job");
    Id f = w.projects[p].facility;
    int stations = w.facilities[f].stations;
    place(w, 2, w.facilities[f].pos);
    w.beginProjectWork(2, p);
    w.time += 60;
    w.workProject(p, 60);
    w.crewContractTick();
    require(w.projects[p].state == ProjectState::Completed && !w.crewContracts[c].active,
            "Contract not released");
    w.workProject(p, 60);
    require(w.facilities[f].stations == stations + 1, "Completion ran twice");
    w.validate();
  });
  test("A worker cannot hold simultaneous structural and generic contracts", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    rich(w);
    Id structure = w.proposePartition(w.dormOwner, 0, {70, 0, 100}, {78, 0, 100}, true);
    w.fundStructuralWork(w.dormOwner, structure);
    rejects([&] { w.assignStructuralTeam(2, structure, t); });
    rejects([&] { w.assignCrewContract(2, t, CrewContractKind::Facility, p); });
  });
  test("Dismissal cancels a helper route without moving the worker", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    w.travel(3, w.crewContractDestination(3, c), TaskKind::CrewWork, c);
    Vec3 before = w.position(3);
    w.removeConstructionWorker(3, t, 3);
    require(length(w.position(3) - before) < .001f && w.residents[3].route.empty() &&
                w.residents[3].task == TaskKind::None,
            "Dismissal teleported or retained helper task");
    w.validate();
  });
  test("Releasing helpers preserves the primary contract and escrow", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    attend(w, c);
    Money cash = w.accounts[w.projects[p].escrow].balance;
    w.cancelCrewContract(2, c);
    require(w.projects[p].worker == 2 && w.projects[p].state == ProjectState::Working &&
                w.accounts[w.projects[p].escrow].balance == cash,
            "Cancellation destroyed original contract");
    w.validate();
  });
  test("Voluntary crews respect a manually controlled foreman", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    w.residents[2].automatic = false;
    rejects([&] { w.assignCrewContract(w.dormOwner, t, CrewContractKind::Facility, p); });
    w.assignCrewContract(2, t, CrewContractKind::Facility, p);
  });
  test("A manual foreman can take over after losing the lead without rebuying cargo", [] {
    auto w = small();
    Id p = renovation(w), t = crew(w, w.projects[p].source);
    w.residents[2].automatic = false;
    w.assignBuilder(p, 3);
    Id contract = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    place(w, 3, w.facilities[w.projects[p].source].pos + Vec3{0, 0, 1.6f});
    w.collectMaterials(3, p);
    Id cargo = w.projects[p].materialItem;
    Vec3 dropped = w.position(3);
    Money escrow = w.accounts[w.projects[p].escrow].balance;
    w.kill(3);
    w.crewContractTick();
    require(w.projects[p].worker == none, "A manual foreman was assigned without accepting");
    w.takeCrewLead(2, contract);
    require(w.projectWorkDestination(p).x == dropped.x && w.projects[p].worker == 2 &&
                w.constructionTeams[t].contract == contract,
            "Foreman did not take over the existing assignment and route to the dropped crate");
    place(w, 2, dropped);
    w.collectMaterials(2, p);
    require(w.residents[2].carrying == cargo && w.accounts[w.projects[p].escrow].balance == escrow,
            "The incoming lead did not retain the original shipment and funding");
    w.validate();
  });
  test("Save and restore preserves the assignment and attendance", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    Id c = w.assignCrewContract(2, t, CrewContractKind::Facility, p);
    supplyRenovation(w, p);
    attend(w, c);
    std::string file = "/tmp/mega-crew-test.mdsave";
    w.save(file);
    auto v = World::load(file);
    require(v.crewContractFor(3) == c && v.crewContracts[c].attendance.contains(3),
            "Lost saved attendance");
    v.time += 30;
    v.crewContractTick();
    require(v.projects[p].remaining < w.projects[p].remaining, "Restored helper did not work");
    v.validate();
  });
  test("Housing assistants wait for the lead to deliver actual supplies", [] {
    auto w = small();
    rich(w);
    Id p = w.commissionBed(w.dormOwner, 0, {70, 0, 100});
    Id t = crew(w, w.housingWorks[p].workshop);
    Id c = w.assignCrewContract(2, t, CrewContractKind::Housing, p);
    attend(w, c);
    double before = w.housingWorks[p].remaining;
    w.time += 60;
    w.crewContractTick();
    require(w.housingWorks[p].remaining == before, "Housing built without materials");
    rejects([&] { w.beginHousingWork(3, p); });
    place(w, 2, w.housingWorkDestination(p));
    w.beginHousingWork(2, p);
    w.housingWorkTick();
    require(w.housingWorks[p].material != none, "Lead did not collect material");
    place(w, 2, w.housingWorkDestination(p));
    w.beginHousingWork(2, p);
    w.housingWorkTick();
    require(w.housingWorks[p].supplied, "Lead did not supply housing");
    w.time += 60;
    w.crewContractTick();
    require(w.housingWorks[p].remaining < before, "Housing helper did not work");
    w.validate();
  });
  test("Expansion helper wages conserve its progress payments", [] {
    auto w = small();
    rich(w);
    Id p = w.commissionExpansion(w.dormOwner, 0, 656, 640);
    Id t = crew(w, w.expansions[p].workshop);
    Id c = w.assignCrewContract(2, t, CrewContractKind::Expansion, p);
    attend(w, c);
    double before = w.expansions[p].remaining;
    w.time += 60;
    w.crewContractTick();
    require(w.expansions[p].remaining == before, "Unsupplied expansion progressed");
    place(w, 2, w.expansionDestination(p));
    w.beginExpansionWork(2, p);
    w.workExpansion(p, 60);
    place(w, 2, w.expansionDestination(p));
    w.beginExpansionWork(2, p);
    w.workExpansion(p, 60);
    require(w.expansions[p].supplied, "Lead failed to supply expansion");
    w.time += 60;
    w.crewContractTick();
    require(w.expansions[p].remaining < before && w.expansions[p].paid > 0,
            "Expansion did not pay crew progress");
    require(total(w) == 0, "Expansion crew created money");
    w.validate();
  });
  test("Repair assistants preserve the specialist completion wage", [] {
    auto w = small();
    rich(w);
    Id f = w.nearestAt({0, 0, 0}, FacilityKind::Food);
    w.facilities[f].condition = .5f;
    w.facilities[f].manager = w.dormOwner;
    Id p = w.requestRepair(w.dormOwner, f), shop = w.repairs[p].workshop;
    w.chooseJob(4, Role::Repairer, shop);
    w.residents[4].routine.shiftStart = 0;
    w.residents[4].routine.shiftHours = 24;
    w.residents[4].routine.daysOff = 0;
    w.residents[4].automatic = true;
    w.assignRepair(4, p);
    Id t = crew(w, shop), c = w.assignCrewContract(2, t, CrewContractKind::Repair, p);
    attend(w, c);
    double before = w.repairs[p].remaining;
    w.time += 60;
    w.crewContractTick();
    require(w.repairs[p].remaining == before, "Unsupplied repair progressed");
    place(w, 4, w.facilities[shop].pos);
    w.residents[4].activity = Activity::Working;
    w.repairTick();
    place(w, 4, w.facilities[f].pos);
    w.residents[4].activity = Activity::Working;
    w.time += 60;
    w.crewContractTick();
    require(w.repairs[p].remaining < before, "Supplied repair did not progress");
    w.validate();
    w.repairs[p].remaining = 1;
    w.repairTick();
    w.time += 60;
    w.repairTick();
    w.crewContractTick();
    require(w.repairs[p].complete && w.accounts[w.repairs[p].escrow].balance == 0,
            "Specialist final settlement failed");
    w.validate();
  });
  test("Idle foremen choose funded local work without conscripting manual members", [] {
    auto w = small();
    Id p = renovation(w),
       t = crew(w, w.nearestAt(w.facilities[w.projects[p].facility].pos, FacilityKind::Workshop));
    w.residents[3].automatic = false;
    Vec3 before = w.position(3);
    w.crewContractDecision(2);
    require(w.constructionTeams[t].contract != none && w.projects[p].worker == 2,
            "Foreman ignored available contract");
    require(w.residents[3].route.empty() && length(w.position(3) - before) < .001f,
            "Manual helper commandeered");
    w.validate();
  });
  test("Expansion materials survive interruption and death as recoverable cargo", [] {
    auto w = small();
    rich(w);
    Id p = w.commissionExpansion(w.dormOwner, 0, 656, 640);
    Id shop = w.expansions[p].workshop;
    builder(w, 2, shop);
    w.assignExpansion(2, p);
    place(w, 2, w.expansionDestination(p));
    w.beginExpansionWork(2, p);
    w.workExpansion(p, 60);
    Id material = w.expansions[p].material;
    require(material != none, "No expansion cargo");
    Vec3 at = w.position(2);
    w.kill(2);
    require(w.items[material].carrier == none && !w.items[material].consumed &&
                length(w.items[material].pos - at) < .001f,
            "Death destroyed/teleported material");
    builder(w, 3, shop);
    w.assignExpansion(3, p);
    place(w, 3, w.expansionDestination(p));
    w.beginExpansionWork(3, p);
    w.workExpansion(p, 60);
    require(w.residents[3].carrying == material,
             "Replacement worker did not recover original cargo");
    w.items[material].durability = 0;
    auto paid = w.expansions[p].paid;
    auto escrow = w.expansions[p].escrow;
    auto cash = w.accounts[escrow].balance;
    w.workExpansion(p, 60);
    require(w.expansions[p].paid == paid && w.accounts[escrow].balance == cash,
            "Unusable expansion cargo changed prior payments");
    w.replaceConstructionMaterials(w.dormOwner, CrewContractKind::Expansion, p, 0);
    require(w.expansions[p].paid == paid && w.accounts[escrow].balance == cash &&
                w.expansions[p].material == none && w.residents[3].carrying == none,
            "Expansion authorization charged for pickup or kept the failed cargo attached");
    place(w, 3, w.expansionDestination(p));
    w.beginExpansionWork(3, p);
    w.workExpansion(p, 60);
    require(w.expansions[p].material != material &&
                w.usableConstructionMaterials(w.expansions[p].material),
            "Replacement cargo did not originate at the workshop");
    cash = w.accounts[escrow].balance;
    Money payer = w.accounts[w.dormAccount].balance;
    w.cancelConstruction(w.dormOwner, CrewContractKind::Expansion, p);
    require(w.expansions[p].cancelled && w.floorPlans[0].width == 640 &&
                w.accounts[w.dormAccount].balance == payer + cash &&
                w.items[w.expansions[p].material].reservedAt == none,
            "Cancelling expansion did not preserve the original slab and settle unspent escrow");
    w.validate();
  });
  test("A damaged delivered facility crate holds the crew until a funded replacement arrives", [] {
    auto w = small();
    rich(w);
    Id id = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    auto &p = w.projects[id];
    Id team = crew(w, p.source);
    Id contract = w.assignCrewContract(2, team, CrewContractKind::Facility, id);
    supplyRenovation(w, id);
    Id damaged = p.materialItem;
    attend(w, contract);
    w.items[damaged].durability = .15f;
    double work = p.remaining;
    Money cash = w.accounts[p.escrow].balance;
    w.time += 60;
    w.crewContractTick();
    w.workProject(id, 60);
    require(p.remaining == work && w.accounts[p.escrow].balance == cash &&
                w.crewContracts[contract].attendance.empty() &&
                p.blocked == "structure.error.replacement_materials",
            "A supplied crew worked or was paid after its crate was damaged");
    rejects([&] { w.replaceConstructionMaterials(3, CrewContractKind::Facility, id, 10000); });
    w.replaceConstructionMaterials(w.dormOwner, CrewContractKind::Facility, id, 10000);
    require(!p.materialsDelivered && p.materialItem == none && w.items[damaged].consumed &&
                w.accounts[p.escrow].balance == cash + 10000,
            "Facility replacement did not separate authorized funding from delivery");
    supplyRenovation(w, id);
    w.time += 60;
    w.workProject(id, 60);
    require(p.materialsDelivered && p.materialItem != damaged && p.remaining < work,
            "Physically delivered replacement did not resume the original job");
    w.validate();
  });
  test("Cancelling funded facility work drops usable cargo and pays one physical buyback", [] {
    auto w = small();
    rich(w);
    Id id = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    auto &p = w.projects[id];
    Id team = crew(w, p.source);
    Id contract = w.assignCrewContract(2, team, CrewContractKind::Facility, id);
    place(w, 2, w.facilities[p.source].pos);
    w.collectMaterials(2, id);
    Id material = p.materialItem;
    Vec3 dropped{100, 0, 100};
    place(w, 2, dropped);
    double remaining = p.remaining;
    rejects([&] { w.topUpConstruction(3, CrewContractKind::Facility, id, 15000); });
    Money beforeTopUp = w.accounts[p.escrow].balance;
    w.topUpConstruction(w.dormOwner, CrewContractKind::Facility, id, 15000);
    require(w.accounts[p.escrow].balance == beforeTopUp + 15000 && p.remaining == remaining,
            "A top-up did not transfer just the additional funds");
    Money payer = w.accounts[w.dormAccount].balance;
    Money unspent = w.accounts[p.escrow].balance;
    int stock = w.facilities[p.source].stock;
    rejects([&] { w.cancelConstruction(3, CrewContractKind::Facility, id); });
    w.cancelConstruction(w.dormOwner, CrewContractKind::Facility, id);
    require(p.cancelled && p.remaining == remaining && w.facilities[p.facility].demolished &&
                !w.crewContracts[contract].active && p.worker == none &&
                w.accounts[w.dormAccount].balance == payer + unspent &&
                w.accounts[p.escrow].balance == 0 && w.residents[2].carrying == none &&
                length(w.items[material].pos - dropped) < .01f,
            "Cancellation altered progress, retained the crew, or lost refundable money or cargo");
    rejects([&] { w.cancelConstruction(w.dormOwner, CrewContractKind::Facility, id); });
    auto file = std::filesystem::temp_directory_path() / "mega-construction-salvage.mdsave";
    w.save(file);
    auto loaded = World::load(file);
    std::filesystem::remove(file);
    std::filesystem::remove(file.string() + ".meta.json");
    place(loaded, 3, dropped + Vec3{8, 0, 0});
    rejects([&] { loaded.collectConstructionSalvage(3, CrewContractKind::Facility, id); });
    place(loaded, 3, dropped);
    loaded.collectConstructionSalvage(3, CrewContractKind::Facility, id);
    rejects([&] { loaded.returnConstructionSalvage(3, CrewContractKind::Facility, id); });
    place(loaded, 3, loaded.facilities[p.source].pos);
    Money beforeBuyback = loaded.accounts[w.dormAccount].balance;
    loaded.returnConstructionSalvage(3, CrewContractKind::Facility, id);
    require(loaded.facilities[p.source].stock == stock + p.materials &&
                loaded.items[material].consumed &&
                loaded.accounts[w.dormAccount].balance == beforeBuyback + 20000 * p.materials,
            "Physical return did not restore stock and settle the buyback");
    rejects([&] { loaded.returnConstructionSalvage(3, CrewContractKind::Facility, id); });
    loaded.validate();
  });
  test("Cancelled housing and repair contracts leave their original assets unchanged", [] {
    auto w = small();
    rich(w);
    auto payer = w.dormAccount;
    auto actor = w.dormOwner;
    Id bed = w.commissionBed(actor, 0, {70, 0, 100});
    Id site = w.nearestAt({0, 0, 0}, FacilityKind::Food);
    w.facilities[site].manager = actor;
    w.facilities[site].owner = payer;
    w.facilities[site].condition = .5f;
    Id repair = w.requestRepair(actor, site);
    auto cash = w.accounts[payer].balance;
    auto refund = w.accounts[w.housingWorks[bed].escrow].balance +
                  w.accounts[w.repairs[repair].escrow].balance;
    w.cancelConstruction(actor, CrewContractKind::Housing, bed);
    w.cancelConstruction(actor, CrewContractKind::Repair, repair);
    require(w.housingWorks[bed].cancelled && !w.housing[w.housingWorks[bed].home].active &&
                w.repairs[repair].cancelled && w.facilities[site].condition == .5f &&
                w.accounts[payer].balance == cash + refund,
            "Cancellation built a home, repaired the business, or misdirected a refund");
    w.validate();
  });
  test("Material delivery at clock-off remains delivered without unpaid construction", [] {
    auto w = small();
    rich(w);
    Id shop = workshop(w);
    builder(w, 2, shop);
    Id job = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    w.assignBuilder(job, 2);
    place(w, 2, w.facilities[w.projects[job].source].pos);
    w.collectMaterials(2, job);
    auto &p = w.projects[job];
    Id cargo = p.materialItem;
    place(w, 2, w.facilities[p.facility].pos + Vec3{0, 0, 1.6f});
    auto &r = w.residents[2];
    r.routine.shiftStart = 6;
    r.routine.shiftHours = 8;
    w.time = 20 * 3600;
    r.task = TaskKind::ConstructionDrop;
    r.target = job;
    Money before = w.accounts[p.escrow].balance;
    double remaining = p.remaining;
    w.arrive(2);
    require(p.materialsDelivered && r.carrying == none && w.items[cargo].carrier == none &&
                length(w.items[cargo].pos - w.facilities[p.facility].pos) < .01f,
            "Clock-off lost or relocated the physical shipment");
    require(r.activity == Activity::Idle && p.workAt < 0,
            "Off-shift delivery started a construction shift");
    w.time += 60;
    w.workProject(job, 60);
    require(p.remaining == remaining && w.accounts[p.escrow].balance == before,
            "Clocked-off worker advanced construction or received wages");
    w.time = 34 * 3600;
    w.beginProjectWork(2, job);
    w.time += 60;
    w.workProject(job, 60);
    require(p.remaining < remaining && w.accounts[p.escrow].balance < before,
            "Next shift did not resume the same supplied paid contract");
    require(total(w) == 0, "Resumption created money");
    w.validate();
  });
  test("Construction-site arrival after shift end is a normal wait", [] {
    auto w = small();
    rich(w);
    Id shop = workshop(w);
    builder(w, 2, shop);
    Id job = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    w.assignBuilder(job, 2);
    place(w, 2, w.facilities[w.projects[job].source].pos);
    w.collectMaterials(2, job);
    auto &p = w.projects[job];
    place(w, 2, w.facilities[p.facility].pos + Vec3{0, 0, 1.6f});
    w.deliverMaterials(2, job);
    auto &r = w.residents[2];
    r.routine.shiftStart = 6;
    r.routine.shiftHours = 8;
    w.time = 20 * 3600;
    r.task = TaskKind::Work;
    r.target = p.facility;
    w.arrive(2);
    require(r.activity == Activity::Idle && p.workAt < 0 && p.worker == 2 &&
                p.state == ProjectState::Working && p.materialsDelivered,
            "End-of-shift arrival lost the contract or began work");
    w.validate();
  });
  test("An off-shift workshop arrival does not buy another material shipment", [] {
    auto w = small();
    rich(w);
    Id shop = workshop(w);
    builder(w, 2, shop);
    Id job = w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 0, {70, 0, 100}, 1);
    w.assignBuilder(job, 2);
    place(w, 2, w.facilities[w.projects[job].source].pos + Vec3{0, 0, 1.6f});
    auto &r = w.residents[2];
    r.routine.shiftStart = 6;
    r.routine.shiftHours = 8;
    w.time = 20 * 3600;
    r.task = TaskKind::ConstructionPickup;
    r.target = job;
    Money escrow = w.accounts[w.projects[job].escrow].balance;
    int stock = w.facilities[w.projects[job].source].stock;
    w.arrive(2);
    require(w.projects[job].materialItem == none && r.carrying == none &&
                w.accounts[w.projects[job].escrow].balance == escrow &&
                w.facilities[w.projects[job].source].stock == stock,
            "Off-shift workshop arrival spent reserved money or stock");
    w.time = 34 * 3600;
    w.collectMaterials(2, job);
    require(w.projects[job].materialItem != none && r.carrying == w.projects[job].materialItem,
            "Next shift could not collect its contracted material");
    w.validate();
  });
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
