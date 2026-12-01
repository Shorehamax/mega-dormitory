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
static Id disputedBed(World &w, Id tenant) {
  Id id = w.residentHomes[tenant];
  auto &home = w.housing[id];
  home.owner = w.dormAccount;
  home.custom = true;
  home.location = {70, home.floor * 3.f, 100};
  w.invalidateGeometry(home.floor);
  return id;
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
static Id partition(World &w, bool door = true) {
  return w.proposePartition(w.dormOwner, 0, {70, 0, 100}, {78, 0, 100}, door);
}
static Id crew(World &w, Id shop) {
  builder(w, 2, shop);
  builder(w, 3, shop);
  Id t = w.createConstructionTeam(2, shop, 2);
  w.recruitConstructionWorker(2, t, 3);
  return t;
}
static void cleared(World &w, int floor) {
  for (auto &h : w.housing)
    if (h.floor == floor)
      h.active = false;
  for (auto &f : w.facilities)
    if (f.floor == floor) {
      f.open = false;
      f.demolished = true;
    }
  for (auto &vehicle : w.vehicles)
    if (std::abs(vehicle.pos.y - floor * 3.f) < 1.8f)
      vehicle.pos = {110 + vehicle.id * 3.f, 0, 170};
  w.invalidateGeometry(floor);
}
static void equipCrew(World &w, Id job) {
  const auto &p = w.structuralWorks[job];
  for (Id worker : w.constructionTeams[p.team].members)
    if (w.constructionTool(worker) == none) {
      place(w, worker, w.structuralDestination(worker, job));
      w.beginStructuralWork(worker, job);
      w.structuralTick();
      require(w.constructionTool(worker) != none, "Worker did not collect a physical toolkit");
    }
}
static void supply(World &w, Id job) {
  auto &p = w.structuralWorks[job];
  auto &t = w.constructionTeams[p.team];
  p.hauler = t.foreman;
  place(w, p.hauler, w.facilities[p.workshop].pos + Vec3{1.6f, 0, 0});
  w.beginStructuralWork(p.hauler, job);
  w.structuralTick();
  require(p.material != none && !p.supplied, "Materials were not physically collected");
  place(w, p.hauler, p.site);
  w.beginStructuralWork(p.hauler, job);
  w.structuralTick();
  require(p.supplied && w.residents[p.hauler].carrying == none, "Materials not unloaded at site");
  equipCrew(w, job);
}
static void attend(World &w, Id job) {
  auto &p = w.structuralWorks[job];
  for (Id worker : w.constructionTeams[p.team].members) {
    place(w, worker, w.structuralDestination(worker, job));
    w.beginStructuralWork(worker, job);
  }
}
static void finish(World &w, Id job) {
  attend(w, job);
  w.structuralTick();
  for (int i = 0; i < 1000 && w.structuralWorks[job].state != StructuralState::Completed; ++i) {
    w.time += 60;
    w.structuralTick();
  }
  require(w.structuralWorks[job].state == StructuralState::Completed,
          "Physical crew did not finish");
}
int main() {
  test("Recovery pays for shoring, clears real debris and rebuilds only the failed section", [] {
    auto w = small();
    rich(w);
    Vec3 at{75, 15, 99};
    auto section = slabSection(9, 12);
    DeckCut planned{77, 79, 101, 103};
    w.floorPlans[5].openings.push_back(planned);
    w.invalidateGeometry(5);
    require(w.damageSlab(5, at, 1), "No collapse");
    w.advance(1.1 * (1440 / w.config.dayMinutes));
    Id id = w.proposeStructureRecovery(w.dormOwner, 5, section);
    auto &job = w.structuralWorks[id];
    Id chunk = w.structuralDebris(id);
    require(chunk != none && w.items[chunk].pos.y == 12 && !w.structureShored(5, at),
            "Proposal did not report the physical debris below");
    rejects([&] { w.proposeStructureRecovery(w.dormOwner, 5, section); });
    Id team = crew(w, job.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    Id worker = w.constructionTeams[team].foreman;
    rejects([&] { w.clearStructuralDebris(worker, id); });
    supply(w, id);
    attend(w, id);
    for (int n = 0; n < 35 && !job.shored(); ++n) {
      w.time += 60;
      w.structuralTick();
    }
    require(job.shored() && job.remaining == job.total * .75 && w.structureShored(5, at) &&
                !w.layout(5).supported(at) && job.spent > 80000,
            "Shoring did not require paid on-site work or restored the opening too early");
    auto file = std::filesystem::temp_directory_path() / "mega-shored-site.mdsave";
    w.save(file);
    auto loaded = World::load(file);
    std::filesystem::remove(file);
    std::filesystem::remove(file.string() + ".meta.json");
    auto &repair = loaded.structuralWorks[id];
    require(repair.shored() && loaded.structuralDebris(id) == chunk,
            "Reload lost shoring or debris identity");
    Money remainingFunds = loaded.accounts[repair.escrow].balance;
    loaded.time += 60;
    loaded.structuralTick();
    require(loaded.accounts[repair.escrow].balance == remainingFunds &&
                repair.blocked == "structure.error.recovery_debris",
            "Reconstruction earned wages before clearing debris");
    rejects([&] { loaded.clearStructuralDebris(worker, id); });
    place(loaded, worker, loaded.structuralDebrisDestination(worker, id));
    loaded.clearStructuralDebris(worker, id);
    rejects([&] { loaded.clearStructuralDebris(worker, id); });
    place(loaded, worker, loaded.structuralDebrisDestination(worker, id));
    loaded.clearStructuralDebris(worker, id);
    require(loaded.items[chunk].consumed && loaded.structuralDebris(id) == none,
            "Physical hauling failed to dispose of the original rubble");

    Item belongings;
    belongings.id = Id(loaded.items.size());
    belongings.owner = loaded.residents[6].account;
    belongings.pos = at;
    loaded.items.push_back(belongings);
    attend(loaded, id);
    loaded.time += 60;
    loaded.structuralTick();
    require(repair.blocked == "structure.error.contents" && !loaded.layout(5).supported(at),
            "An obstructed recovery closed the hole anyway");
    place(loaded, 6, {75, 15, 94});
    loaded.items[belongings.id].pos = loaded.position(6);
    loaded.collectBelonging(6, belongings.id);
    finish(loaded, id);
    require(loaded.layout(5).supported(at) && !loaded.layout(5).supported({78, 15, 102}) &&
                !loaded.structureShored(5, at) && loaded.floorPlans[5].slabIntegrity.empty() &&
                loaded.items[belongings.id].carrier == 6 &&
                loaded.items[belongings.id].owner == belongings.owner &&
                loaded.accounts[repair.escrow].balance == 0,
            "Recovery lost a planned opening, property claim, or contract settlement");
    loaded.validate();
  });
  test("Cancelling shoring keeps the hole and returns only locally recovered usable materials", [] {
    auto w = small();
    rich(w);
    Vec3 at{75, 15, 99};
    require(w.damageSlab(5, at, 1), "No collapse");
    w.advance(1.1 * (1440 / w.config.dayMinutes));
    Id id = w.proposeStructureRecovery(w.dormOwner, 5, slabSection(9, 12));
    auto &job = w.structuralWorks[id];
    Id team = crew(w, job.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    supply(w, id);
    attend(w, id);
    for (int n = 0; n < 35 && !job.shored(); ++n) {
      w.time += 60;
      w.structuralTick();
    }
    require(job.shored(), "The crew did not complete shoring");
    Id debris = w.structuralDebris(id);
    Id worker = w.constructionTeams[team].foreman;
    place(w, worker, w.structuralDebrisDestination(worker, id));
    w.clearStructuralDebris(worker, id);
    Money funds = w.accounts[job.payer].balance;
    Money refund = w.accounts[job.escrow].balance;
    w.cancelStructuralWork(w.dormOwner, id);
    require(!w.structureShored(5, at) && !w.layout(5).supported(at) &&
                w.accounts[job.payer].balance == funds + refund &&
                w.structuralDebris(id) == debris && w.items[debris].carrier == none,
            "Cancellation restored the slab, erased rubble or mis-settled funds");
    rejects([&] { w.returnStructuralSalvage(worker, id); });
    place(w, worker, w.items[job.material].pos);
    w.collectStructuralSalvage(worker, id);
    place(w, worker, w.facilities[job.workshop].pos + Vec3{1.6f, 0, 0});
    w.returnStructuralSalvage(worker, id);
    rejects([&] { w.returnStructuralSalvage(worker, id); });
    require(w.accounts[job.payer].balance == funds + refund + 60000,
            "Physical salvage was not bought back exactly once");
    w.validate();
  });
  test("A paid partition repair restores the same title and doorway", [] {
    auto w = small();
    rich(w);
    Id owner = w.residents[7].account;
    w.interiorWalls.push_back({0, owner, 5, {75, 15, 90}, {75, 15, 98}, true, true, 2, .2f});
    require(w.damagePartition(0, 1), "The wall did not fail");
    Id id = w.proposeStructureRecovery(w.dormOwner, 5, {}, 0);
    Id team = crew(w, w.structuralWorks[id].workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    supply(w, id);
    finish(w, id);
    const auto &wall = w.interiorWalls[0];
    require(wall.active && wall.integrity == 1 && wall.owner == owner && wall.doorWidth == 2 &&
                wall.doorOffset == .2f && wall.door,
            "Recovery replaced the original partition title or door");
    w.validate();
  });
  test("Installed temporary shoring protects a standing gallery from moderate excess load", [] {
    auto w = small();
    rich(w);
    Vec3 at{7, 15, 12};
    require(w.damageSlab(5, at, .7f), "The gallery did not become unsafe");
    Id id = w.proposeStructureRecovery(w.dormOwner, 5, slabSection(0, 1));
    auto &job = w.structuralWorks[id];
    Id team = crew(w, job.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    supply(w, id);
    attend(w, id);
    for (int n = 0; n < 35 && !job.shored(); ++n) {
      w.time += 60;
      w.structuralTick();
    }
    float integrity = w.floorPlans[5].slabIntegrity.at({0, 1});
    w.vehicles[3].pos = at;
    w.structuralLoadTick();
    require(job.shored() && w.floorPlans[5].slabIntegrity.at({0, 1}) == integrity,
            "A shored gallery continued to buckle under the same load");
    w.cancelStructuralWork(w.dormOwner, id);
    w.structuralLoadTick();
    require(w.floorPlans[5].slabIntegrity.at({0, 1}) < integrity,
            "Removing temporary shoring did not restore the original load limit");
    w.validate();
  });
  test("A delivered crate that falls must be recovered before its contract can resume", [] {
    auto w = small();
    rich(w);
    Id id = w.proposePartition(w.dormOwner, 5, {71, 15, 100}, {78, 15, 100}, true);
    auto &work = w.structuralWorks[id];
    Id team = crew(w, work.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    supply(w, id);
    Id crate = work.material;
    auto owner = w.items[crate].owner;
    Id worker = work.hauler;
    place(w, worker, {84, 15, 100});
    w.residents[worker].automatic = false;
    auto remaining = work.remaining;
    require(w.damageSlab(5, work.site, 1) && w.airborneItems.contains(crate) && !work.supplied,
            "A displaced crate still counted as delivered");
    w.advance(1.2 * (1440 / w.config.dayMinutes));
    require(w.items[crate].pos.y == 12 && w.items[crate].owner == owner &&
                work.remaining == remaining && !work.supplied,
            "The displaced shipment or work progressed without real attendance and cargo");
    place(w, worker, w.items[crate].pos);
    require(w.recoverConstructionMaterials(worker, crate) && w.residents[worker].carrying == crate,
            "The contractor could not physically recover the original crate");
    w.validate();
  });
  test("Real parked weight and landed freight overload a gallery only while present", [] {
    auto w = small();
    Vec3 gallery{7, 15, 12};
    Id car = 2;
    w.vehicles[car].pos = gallery;
    Id shop = workshop(w);
    Id owner = w.facilities[shop].manager;
    w.pay(0, w.operatingAccount(shop), 4000000, "test-freight-capital");
    Id shipment = w.requestStock(owner, shop, 900);
    Id cargo = w.freight[shipment].item;
    auto ground = w.items[cargo].pos;
    w.schedule(w.time + 60, EventKind::FacilityTick, 0);
    w.advance(60 * 2);
    require(w.floorPlans[5].slabIntegrity.empty(), "One compact car should fit this gallery's load");
    w.items[cargo].pos = gallery + Vec3{0, 0, 1.5f};
    w.advance(60 * 23);
    require(w.structuralDangerAt(gallery) > 0 && w.layout(5).supported(gallery),
            "The physical crate and car did not cause an overload warning");
    float damage = w.floorPlans[5].slabIntegrity.at({0, 1});
    w.items[cargo].pos = ground;
    w.advance(60 * 5);
    require(w.floorPlans[5].slabIntegrity.at({0, 1}) == damage,
            "Damage continued after the excess weight left");
    w.items[cargo].pos = gallery + Vec3{0, 0, 1.5f};
    w.advance(60 * 20);
    require(!w.layout(5).supported(gallery) && w.fireOpening(5, gallery) &&
                w.accounts[w.freight[shipment].escrow].balance == w.freight[shipment].fee,
            "Overload did not cause local support loss or preserve the freight contract");
    w.validate();
  });
  test("Unsafe slab sections reroute walking and failed sections open the same physical hole", [] {
    auto w = small();
    constexpr int floor = 5;
    Vec3 start{68, 15, 100}, site{76, 15, 100}, finish{84, 15, 100};
    require(w.clearPosition(site) && w.structuralDangerAt(site) == 0 &&
                w.floorPath(start, finish).size() == 2,
            "The fixture needs a healthy, unobstructed slab");
    require(!w.damageSlab(0, {76, 0, 100}, 1) &&
                !w.damageSlab(floor, {0, 15, 0}, 1),
            "The entrance or existing shaft unexpectedly acquired slab damage");
    require(w.damageSlab(floor, site, .7f) && w.clearPosition(site) &&
                w.supportHeight(site, site.y) == site.y && w.structuralDangerAt(site) > .02f &&
                w.fireDangerAt(site) == 0 && w.floorPath(start, finish).size() > 2,
            "The unsafe section must still support weight while generating a walking detour");
    Id resident = 7;
    place(w, resident, site);
    require(w.evacuate(resident) && w.residents[resident].task == TaskKind::Evacuate &&
                w.structuralDangerAt(w.residents[resident].route.back().p) == 0,
            "A resident standing on a warning section could not walk to safety");
    auto before = w.position(resident);
    require(w.damageSlab(floor, site, 1.f) && w.position(resident).x == before.x &&
                w.position(resident).z == before.z && !w.clearPosition(site) &&
                w.supportHeight(site, site.y) == site.y - 3 && w.fireOpening(floor, site),
            "Failure must remove physical support without snapping a resident away");
    auto layout = w.layout(floor);
    auto slabs = layout.slabs(floor);
    require(!supportedFootprint(layout, {site - Vec3{.5f, 0, .5f},
                                         site + Vec3{.5f, 1, .5f}}, floor) &&
                std::none_of(slabs.begin(), slabs.end(),
                             [&](const Slab &piece) {
                               return std::abs(site.x - piece.center.x) < piece.size.x / 2 &&
                                      std::abs(site.z - piece.center.z) < piece.size.z / 2;
                             }),
            "A failed area was still accepted for construction or would still render solid");
    Vec3 gallery{7, 15, 12};
    require(w.damageSlab(floor, gallery, 1.f) &&
                w.layout(floor).shaftRailSpans(1).size() == 2,
            "The gallery kept a floating railing over its failed edge");
    w.validate();
  });
  test("Slab and partition integrity survive saves and reject invalid state", [] {
    auto w = small();
    w.interiorWalls.push_back({0, w.dormAccount, 5, {68, 15, 87}, {68, 15, 93}, false, true});
    Vec3 from{66, 16.4f, 90}, to{70, 16.4f, 90}, slab{76, 15, 100};
    require(!w.lineOfSight(from, to) && w.damagePartition(0, .63f) && !w.lineOfSight(from, to) &&
                w.damageSlab(5, slab, .7f),
            "Unsafe elements should remain in place");
    auto file = std::filesystem::temp_directory_path() / "mega-structural-integrity.mdsave";
    w.save(file);
    auto loaded = World::load(file);
    std::filesystem::remove(file);
    std::filesystem::remove(file.string() + ".meta.json");
    require(loaded.interiorWalls[0].integrity == w.interiorWalls[0].integrity &&
                loaded.floorPlans[5].slabIntegrity == w.floorPlans[5].slabIntegrity &&
                loaded.structuralDangerAt(slab) == w.structuralDangerAt(slab),
            "Reload lost damage or warnings");
    require(loaded.damagePartition(0, 1) && loaded.lineOfSight(from, to) &&
                !loaded.interiorWalls[0].active,
            "A failed partition still blocked sight");
    loaded.validate();
    loaded.floorPlans[5].slabIntegrity[{900, 900}] = .1f;
    rejects([&] { loaded.validate(); });
  });
  test("Partition proposal is reversible and requires permission, supported space and funds", [] {
    auto w = small();
    Id p = partition(w);
    require(!w.interiorWalls[0].active, "Proposal changed collision");
    w.config.mode = Mode::Survival;
    rejects([&] { w.proposePartition(2, 0, {80, 0, 100}, {88, 0, 100}, true); });
    rejects([&] { w.proposePartition(w.dormOwner, 0, {70, 0, 100}, {71, 0, 101}, true); });
    w.accounts[w.dormAccount].balance = 0;
    rejects([&] { w.fundStructuralWork(w.dormOwner, p); });
    require(w.structuralWorks[p].state == StructuralState::Proposed, "Unfunded project advanced");
  });
  test("Actual materials, attending crew, wages and contractor profit complete a partition", [] {
    auto w = small();
    rich(w);
    auto before = total(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    auto amount = w.accounts[w.residents[2].account].balance;
    supply(w, p);
    finish(w, p);
    require(w.interiorWalls[0].active && w.accounts[w.structuralWorks[p].escrow].balance == 0,
            "Completion not settled");
    require(w.accounts[w.residents[2].account].balance > amount, "Worker not paid");
    require(total(w) == before, "Construction created money");
    w.validate();
  });
  test("Partition doorway, wall contact, sight and paths share geometry", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    supply(w, p);
    finish(w, p);
    require(w.clearPosition({74, 0, 100}) && !w.clearPosition({71, 0, 100}),
            "Doorway collision mismatch");
    require(!w.lineOfSight({71, 1.4f, 99}, {71, 1.4f, 101}), "Sight penetrates partition");
    require(w.lineOfSight({74, 1.4f, 99}, {74, 1.4f, 101}), "Open doorway blocks sight");
    auto route = w.floorPath({74, 0, 98}, {74, 0, 102});
    require(!route.empty(), "Doorway cannot be walked through");
    auto moved = w.moveCapsule(4, {71, 0, 99}, {0, 0, 2}, false);
    require(moved.z < 100, "Body penetrated partition");
  });
  test("Only physically attending workers contribute; foreman supervision requires presence", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    supply(w, p);
    place(w, 2, {150, 0, 100});
    auto &j = w.structuralWorks[p];
    Vec3 foreman = w.structuralDestination(2, p), helper = w.structuralDestination(3, p);
    require(length(foreman - helper) >= 1.9f && w.clearPosition(foreman) &&
                w.clearPosition(helper),
            "Workers were assigned overlapping or unsupported standing space");
    place(w, 3, foreman);
    rejects([&] { w.beginStructuralWork(3, p); });
    auto left = j.remaining;
    w.time += 60;
    w.structuralTick();
    require(j.remaining == left, "Remote work credited");
    place(w, 3, helper);
    w.beginStructuralWork(3, p);
    w.structuralTick();
    w.time += 60;
    w.structuralTick();
    require(std::abs(left - j.remaining - 60) < .01, "Absent foreman granted supervision");
    place(w, 2, foreman);
    w.beginStructuralWork(2, p);
    w.structuralTick();
    left = j.remaining;
    w.time += 60;
    w.structuralTick();
    require(std::abs(left - j.remaining - 138) < .01, "Onsite team did not contribute");
  });
  test("A crew cannot take a second assignment or a builder's existing contract", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    Id q = w.proposePartition(w.dormOwner, 0, {90, 0, 100}, {98, 0, 100}, true);
    w.fundStructuralWork(w.dormOwner, q);
    rejects([&] { w.assignStructuralTeam(w.dormOwner, q, t); });
    auto bed = w.commissionBed(w.dormOwner, 0, {110, 0, 100});
    rejects([&] { w.assignHousingWork(2, bed); });
  });
  test("Unavailable tools pause structural labor until the builder collects a replacement", [] {
    auto w = small();
    rich(w);
    Id id = partition(w);
    auto &job = w.structuralWorks[id];
    Id team = crew(w, job.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    supply(w, id);
    auto &shop = w.facilities[job.workshop];
    Vec3 site = w.structuralDestination(2, id);
    place(w, 3, {150, 0, 110});
    place(w, 2, site);
    w.beginStructuralWork(2, id);
    w.structuralTick();
    Id oldTool = w.constructionTool(2);
    w.items[oldTool].durability = 0;
    Money escrow = w.accounts[job.escrow].balance;
    double work = job.remaining;
    int stock = shop.stock;
    w.time += 60;
    w.structuralTick();
    require(job.remaining == work && job.blocked == "structure.error.tools" &&
                w.accounts[job.escrow].balance == escrow && shop.stock == stock,
            "The builder worked or spent funds remotely without a usable toolkit");
    place(w, 2, w.structuralDestination(2, id));
    w.beginStructuralWork(2, id);
    w.structuralTick();
    require(w.constructionTool(2) != none && w.constructionTool(2) != oldTool &&
                w.accounts[job.escrow].balance == escrow - World::workshopToolPrice &&
                shop.stock == stock - 1,
            "Workshop replacement did not use one physical kit and the real contract budget");
    place(w, 2, site);
    w.beginStructuralWork(2, id);
    w.structuralTick();
    w.time += 60;
    w.structuralTick();
    require(job.remaining < work, "The returning builder did not resume paid work");
    w.validate();
  });
  test("Staggered shifts hand off pickup without transferring a carried crate", [] {
    auto w = small();
    rich(w);
    Id id = partition(w);
    auto &job = w.structuralWorks[id];
    Id team = crew(w, job.workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    auto &foreman = w.residents[2];
    auto &helper = w.residents[3];
    auto &shop = w.facilities[job.workshop];
    int stock = shop.stock;
    foreman.routine.shiftHours = 0;
    w.structuralTick();
    require(job.hauler == 3 && job.material == none, "Pickup was held by the off-shift foreman");
    place(w, 3, w.structuralDestination(3, id));
    w.beginStructuralWork(3, id);
    w.structuralTick();
    Id crate = job.material;
    require(crate != none && w.items[crate].carrier == 3 && shop.stock == stock - 4,
            "The on-shift helper failed to purchase one shipment");
    helper.routine.shiftHours = 0;
    foreman.routine.shiftHours = 24;
    w.structuralTick();
    require(job.hauler == 3 && w.items[crate].carrier == 3 && shop.stock == stock - 4,
            "Changing shifts transferred or repurchased a carried shipment");
    helper.routine.shiftHours = 24;
    place(w, 3, job.site);
    w.beginStructuralWork(3, id);
    w.structuralTick();
    require(job.supplied && w.items[crate].carrier == none, "Only the real carrier can unload");
    w.validate();
  });
  test("Dead hauler drops actual materials and another crew member can recover them", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    auto &j = w.structuralWorks[p];
    j.hauler = 2;
    place(w, 2, w.facilities[j.workshop].pos + Vec3{1.6f, 0, 0});
    w.beginStructuralWork(2, p);
    w.structuralTick();
    Id parcel = j.material;
    w.kill(2);
    w.structuralTick();
    require(w.constructionTeams[t].foreman == 3, "Foreman not replaced");
    place(w, 3, w.items[parcel].pos);
    w.beginStructuralWork(3, p);
    w.structuralTick();
    require(w.items[parcel].carrier == 3, "Dropped materials not recovered");
    place(w, 3, j.site);
    w.beginStructuralWork(3, p);
    w.structuralTick();
    equipCrew(w, p);
    finish(w, p);
    require(j.material == parcel, "Replacement materials were invented");
  });
  test("Cancelled delivered construction refunds only unspent funds and retains real materials",
       [] {
         auto w = small();
         rich(w);
         Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
         w.fundStructuralWork(w.dormOwner, p);
         w.assignStructuralTeam(w.dormOwner, p, t);
         supply(w, p);
         auto before = w.accounts[w.dormAccount].balance;
         auto escrow = w.accounts[w.structuralWorks[p].escrow].balance;
         w.cancelStructuralWork(w.dormOwner, p);
         require(w.accounts[w.dormAccount].balance == before + escrow,
                 "Unspent balance not refunded");
         auto &i = w.items[w.structuralWorks[p].material];
         require(!i.consumed && i.reservedAt == none && i.owner == w.dormAccount,
                 "Paid materials disappeared");
         require(!w.interiorWalls[0].active && w.constructionTeams[t].work == none,
                 "Cancelled crew or geometry remained active");
         w.validate();
       });
  test("A fire-damaged structural crate needs authorized funding and a new physical delivery", [] {
    auto w = small();
    rich(w);
    Id id = partition(w);
    auto &work = w.structuralWorks[id];
    Id workshop = work.workshop;
    Id team = crew(w, workshop);
    w.fundStructuralWork(w.dormOwner, id);
    w.assignStructuralTeam(w.dormOwner, id, team);
    place(w, 2, w.structuralDestination(2, id));
    w.beginStructuralWork(2, id);
    w.structuralTick();
    Id damaged = work.material;
    require(w.usableConstructionMaterials(damaged), "No usable crate was purchased");
    Id fire = w.ignite(workshop, 1);
    w.spreadFireTick({{fire, 4000}});
    w.fires[fire].contained = w.fires[fire].out = true;
    w.fires[fire].heat = w.fires[fire].smoke = 0;
    w.activeFires.erase(workshop);
    w.structuralTick();
    require(!w.usableConstructionMaterials(damaged) &&
                work.blocked == "structure.error.replacement_materials" &&
                w.residents[2].carrying == damaged && !work.supplied,
            "Fire damage did not hold the contract and preserve the original physical crate");
    auto path = std::filesystem::temp_directory_path() / "mega-structural-damage.mdsave";
    w.save(path);
    auto loaded = World::load(path);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
    auto &job = loaded.structuralWorks[id];
    loaded.pay(job.escrow, 0, loaded.accounts[job.escrow].balance - 40000,
               "test-short-replacement-budget");
    auto priorPayer = loaded.accounts[job.payer].balance;
    auto priorBudget = job.budget;
    int stock = loaded.facilities[workshop].stock;
    rejects([&] { loaded.replaceStructuralMaterials(7, id, 160000); });
    rejects([&] { loaded.replaceStructuralMaterials(loaded.dormOwner, id, 0); });
    require(job.material == damaged && loaded.accounts[job.payer].balance == priorPayer,
            "A refused replacement altered the shipment or payer");
    loaded.replaceStructuralMaterials(loaded.dormOwner, id, 160000);
    require(job.material == none && !job.supplied && loaded.items[damaged].consumed &&
                loaded.residents[2].carrying == none && job.budget == priorBudget + 160000 &&
                loaded.facilities[workshop].stock == stock,
            "Authorization delivered remotely or retained the destroyed cargo reservation");
    rejects([&] { loaded.replaceStructuralMaterials(loaded.dormOwner, id, 160000); });
    supply(loaded, id);
    finish(loaded, id);
    require(job.material != damaged && loaded.items[job.material].consumed &&
                loaded.accounts[job.escrow].balance == 0 && total(loaded) == total(w),
            "Replacement was not physically used or settlement left invalid funds");
    loaded.validate();
  });
  test("Completed partitions can be physically removed by a new contract", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    supply(w, p);
    finish(w, p);
    Id q = w.proposePartitionRemoval(w.dormOwner, 0);
    w.fundStructuralWork(w.dormOwner, q);
    w.assignStructuralTeam(w.dormOwner, q, t);
    supply(w, q);
    finish(w, q);
    require(!w.interiorWalls[0].active && w.clearPosition({71, 0, 100}),
            "Demolished wall still blocks walking");
    w.validate();
  });
  test("Intermediate-floor removal preserves indices and affects gravity; rebuilding restores "
       "support",
       [] {
         auto w = small();
         rich(w);
         cleared(w, 5);
         int floors = w.config.floors;
          Id p = w.proposeFloorChange(w.dormOwner, 5, false),
             t = crew(w, w.structuralWorks[p].workshop);
          auto oldParking = w.vehicles[2].pos;
          w.vehicles[2].pos = {100, 15, 100};
          auto impact = w.inspectStructuralWork(p);
          require(std::any_of(impact.begin(), impact.end(), [](const ClearanceEntry &e) {
                    return e.kind == ClearanceKind::Vehicle && e.id == 2 && e.requiresClearance;
                  }),
                  "The parked vehicle was missing from required clearance");
          rejects([&] { w.fundStructuralWork(w.dormOwner, p); });
          w.vehicles[2].pos = oldParking;
          w.fundStructuralWork(w.dormOwner, p);
         w.assignStructuralTeam(w.dormOwner, p, t);
         supply(w, p);
         finish(w, p);
         require(!w.layout(5).supported({100, 15, 100}) && w.config.floors == floors &&
                     w.layout(6).supported({100, 18, 100}),
                 "Floor identity/support changed incorrectly");
         place(w, 4, {100, 15, 100});
         auto hp = w.residents[4].health;
         w.stepBody(4, {}, .1f);
         w.advance(100);
         require(std::abs(w.position(4).y - 12) < .01f && w.residents[4].health < hp,
                 "Body failed to fall through removed slab");
         place(w, 4, {100, 0, 100});
         Id q = w.proposeFloorChange(w.dormOwner, 5, true);
         w.fundStructuralWork(w.dormOwner, q);
         w.assignStructuralTeam(w.dormOwner, q, t);
         supply(w, q);
         finish(w, q);
         require(w.layout(5).supported({100, 15, 100}), "Rebuilt slab has no support");
         w.validate();
       });
  test("Floor removal requires protected housing/business clearance and rejects the entrance", [] {
    auto w = small();
    rich(w);
    rejects([&] { w.proposeFloorChange(w.dormOwner, 0, false); });
    Id p = w.proposeFloorChange(w.dormOwner, 1, false);
    rejects([&] { w.fundStructuralWork(w.dormOwner, p); });
    require(w.floorPlans[1].deck, "Occupied floor was removed");
    cleared(w, 5);
    Id q = w.proposeFloorChange(w.dormOwner, 5, false);
    place(w, 7, {100, 15, 100});
    rejects([&] { w.fundStructuralWork(w.dormOwner, q); });
  });
  test("An active structural floor contract blocks new beds, businesses and expansions", [] {
    auto w = small();
    rich(w);
    cleared(w, 5);
    Id p = w.proposeFloorChange(w.dormOwner, 5, false);
    w.fundStructuralWork(w.dormOwner, p);
    rejects([&] { w.commissionBed(w.dormOwner, 5, {100, 15, 100}); });
    rejects([&] { w.commissionFacility(w.dormOwner, FacilityKind::Toilet, 5, {100, 15, 100}, 1); });
    rejects([&] { w.commissionExpansion(w.dormOwner, 5, 600, 512); });
  });
  test("A ladder cannot dismount onto a removed floor", [] {
    auto w = small();
    cleared(w, 5);
    w.floorPlans[5].deck = false;
    auto &r = w.residents[4];
    r.ladder = 0;
    r.pos = w.layout().ladder(0, 15);
    rejects([&] { w.releaseLadder(4); });
    require(r.ladder == 0, "Unsafe dismount accepted");
  });
  test("Negotiations preserve owner rights, counteroffers, replacement selection and rent debt",
       [] {
         auto w = small();
         rich(w);
         Id home = w.residentHomes[4];
         auto &h = w.housing[home];
         h.owner = w.residents[5].account;
         h.arrears = 5000;
         Id p = w.proposeHomeRemoval(w.dormOwner, home, 1000);
         w.counterHomeRemoval(4, p, 90000);
         w.counterHomeRemoval(5, p, h.price + 50000);
         rejects([&] { w.fundHomeRemoval(w.dormOwner, p); });
         Id replacement = none;
         for (Id i = 0; i < Id(w.housing.size()); ++i)
           if (i != home && w.housing[i].active && w.housing[i].tenant == none) {
             replacement = i;
             break;
           }
         require(replacement != none, "No replacement");
         w.residents[4].automatic = w.residents[5].automatic = true;
         w.reviseHomeRemoval(w.dormOwner, p, 90000, h.price + 50000, replacement);
         require(w.housingWorks[p].consented.contains(4) && w.housingWorks[p].consented.contains(5),
                 "Fair counteroffer not accepted");
         auto before = w.accounts[w.residents[4].account].balance;
         w.fundHomeRemoval(w.dormOwner, p);
         require(w.residentHomes[4] == replacement &&
                     w.accounts[w.residents[4].account].balance == before + 85000,
                 "Compensation/debt/replacement inconsistent");
         require(h.arrears == 0 && h.tenant == none, "Old lease debt survived settlement");
         w.validate();
       });
  test("Refused relocation and changed ownership cannot reuse stale consent", [] {
    auto w = small();
    rich(w);
    Id home = w.residentHomes[4];
    auto &h = w.housing[home];
    Id p = w.proposeHomeRemoval(w.dormOwner, home, 100000);
    w.replyHomeRemoval(4, p, false);
    rejects([&] { w.fundHomeRemoval(w.dormOwner, p); });
    w.consentHomeRemoval(4, p);
    h.owner = w.residents[6].account;
    rejects([&] { w.consentHomeRemoval(6, p); });
    rejects([&] { w.counterHomeRemovalMovingCosts(4, p, 120000); });
    rejects([&] { w.fundHomeRemoval(w.dormOwner, p); });
    w.cancelHomeRemoval(w.dormOwner, p);
    require(w.housing[home].active && w.housing[home].tenant == 4, "Withdrawal changed property");
    w.validate();
  });
  test("Crew, active materials, attendance and negotiation state survive save/reload", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    supply(w, p);
    attend(w, p);
    w.structuralTick();
    Id h = w.proposeHomeRemoval(w.dormOwner, w.residentHomes[6], 100);
    w.counterHomeRemoval(6, h, 100000);
    auto path = std::filesystem::temp_directory_path() / "mega-structural-test.mdsave";
    w.save(path);
    auto loaded = World::load(path);
    require(loaded.constructionTeams[t].members.size() == 2 &&
                loaded.housingWorks[h].demands.at(6) == 100000,
            "Saved work/claims missing");
    finish(loaded, p);
    loaded.validate();
    std::filesystem::remove(path);
  });
  test("A resident who owns and occupies a bed can counter moving costs and buyout separately", [] {
    auto w = small();
    rich(w);
    Id tenant = 4, home = w.residentHomes[tenant];
    w.housing[home].owner = w.residents[tenant].account;
    Money buyout = w.housing[home].price + 45000;
    Money moving = 150000;
    Id work = w.proposeHomeRemoval(w.dormOwner, home, 1000);
    w.counterHomeRemoval(tenant, work, buyout);
    w.counterHomeRemovalMovingCosts(tenant, work, moving);
    auto path = std::filesystem::temp_directory_path() / "mega-dual-housing-claims.mdsave";
    w.save(path);
    auto loaded = World::load(path);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
    auto &offer = loaded.housingWorks[work];
    require(offer.refused.contains(tenant) && offer.demands.at(tenant) == buyout &&
                offer.movingDemand == moving,
            "The second counteroffer overwrote the first or was lost on reload");
    loaded.residents[tenant].automatic = true;
    loaded.reviseHomeRemoval(loaded.dormOwner, work, moving - 1, buyout);
    require(!offer.consented.contains(tenant), "The buyout alone overrode the moving counteroffer");
    loaded.reviseHomeRemoval(loaded.dormOwner, work, moving, buyout);
    require(offer.consented.contains(tenant), "The combined revised offers did not settle both claims");
    loaded.validate();
  });
  test("Malformed construction references and missing entrance support are rejected", [] {
    auto w = small();
    rich(w);
    Id p = partition(w);
    w.structuralWorks[p].workshop = 999999;
    rejects([&] { w.validate(); });
    w = small();
    w.floorPlans[0].deck = false;
    rejects([&] { w.validate(); });
  });
  test("Autonomous crews walk, collect supplies and finish without scripted position changes", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    w.schedule(w.time + 1, EventKind::FacilityTick, 0);
    for (Id id : w.constructionTeams[t].members)
      w.schedule(w.time + 1, EventKind::Decide, id);
    w.advance(6 * 3600);
    require(w.structuralWorks[p].state == StructuralState::Completed,
            "Autonomous real-travel construction failed");
    w.validate();
  });

  test("Connected room partitions allow joints but reject sealing an occupied escape route", [] {
    auto w = small();
    rich(w);
    for (auto &r : w.residents)
      place(w, r.id, {130 + r.id * 2.f, 0, 130});
    Id t = none;
    for (auto ends : {std::pair{Vec3{90, 0, 100}, Vec3{100, 0, 100}},
                      std::pair{Vec3{90, 0, 100}, Vec3{90, 0, 110}},
                      std::pair{Vec3{100, 0, 100}, Vec3{100, 0, 110}}}) {
      Id p = w.proposePartition(w.dormOwner, 0, ends.first, ends.second, false);
      if (t == none)
        t = crew(w, w.structuralWorks[p].workshop);
      w.fundStructuralWork(w.dormOwner, p);
      w.assignStructuralTeam(w.dormOwner, p, t);
      supply(w, p);
      finish(w, p);
    }
    place(w, 7, {95, 0, 105});
    rejects([&] { w.proposePartition(w.dormOwner, 0, {90, 0, 110}, {100, 0, 110}, false); });
    Id door = w.proposePartition(w.dormOwner, 0, {90, 0, 110}, {100, 0, 110}, true);
    require(w.structuralWorks[door].state == StructuralState::Proposed,
            "Safe door proposal rejected");
    w.fundStructuralWork(w.dormOwner, door);
    w.assignStructuralTeam(w.dormOwner, door, t);
    supply(w, door);
    finish(w, door);
    Id wall = w.structuralWorks[door].wall;
    rejects([&] { w.proposeDoorwayEdit(w.dormOwner, wall, false, 1.6f, 0); });
    require(w.interiorWalls[wall].door && w.clearPosition({95, 0, 110}),
            "Rejected edit closed the occupied room");
  });
  test("A funded doorway edit keeps the original wall through reload and changes one real opening",
       [] {
         auto w = small();
         rich(w);
         Id start = partition(w), team = crew(w, w.structuralWorks[start].workshop);
         w.fundStructuralWork(w.dormOwner, start);
         w.assignStructuralTeam(w.dormOwner, start, team);
         supply(w, start);
         finish(w, start);
         Id wall = w.structuralWorks[start].wall;
         rejects([&] { w.proposeDoorwayEdit(w.dormOwner, wall, true, 2, 3.8f); });
         Id edit = w.proposeDoorwayEdit(w.dormOwner, wall, true, 2, 2);
         rejects([&] { w.proposePartitionRemoval(w.dormOwner, wall); });
         w.fundStructuralWork(w.dormOwner, edit);
         require(w.clearPosition({74, 0, 100}) && !w.clearPosition({76, 0, 100}),
                 "Funding changed the finished wall before physical work");
         auto path = std::filesystem::temp_directory_path() / "mega-doorway-edit.mdsave";
         w.save(path);
         auto loaded = World::load(path);
         require(loaded.structuralWorks[edit].replacesWall == wall &&
                     loaded.clearPosition({74, 0, 100}),
                 "Pending edit or the live passage was lost on reload");
          loaded.assignStructuralTeam(loaded.dormOwner, edit, team);
          supply(loaded, edit);
          place(loaded, 7, {74, 0, 94});
          Vec3 destination{74, 0, 106};
          loaded.travel(7, destination, TaskKind::None, none);
          require(loaded.residents[7].route.size() == 2, "The old doorway wasn't used directly");
          attend(loaded, edit);
          loaded.structuralWorks[edit].remaining = 1;
          loaded.structuralTick();
          loaded.time += 10;
          Vec3 before = loaded.position(7);
          loaded.structuralTick();
          const auto &closed = loaded.interiorWalls[wall];
         require(closed.active && closed.doorWidth == 2 && closed.doorOffset == 2 &&
                     !loaded.clearPosition({74, 0, 100}) && loaded.clearPosition({76, 0, 100}) &&
                     loaded.lineOfSight({76, 1.5f, 98}, {76, 1.5f, 102}) &&
                     !loaded.lineOfSight({74, 1.5f, 98}, {74, 1.5f, 102}) &&
                     loaded.accounts[loaded.structuralWorks[edit].escrow].balance == 0,
                  "The installed edit did not preserve wall identity, move clearance or settle escrow");
          const auto &reroute = loaded.residents[7].route;
          require(reroute.size() > 2 && loaded.near(7, before, .05f) &&
                      length(reroute.back().p - destination) < .05f,
                  "A resident did not detour from their current position around the closed passage");
          loaded.advance(650);
          require(loaded.near(7, destination, .05f), "The doorway detour never reached its goal");
         loaded.validate();
         std::filesystem::remove(path);
         std::filesystem::remove(path.string() + ".meta.json");
       });
  test("New plots need continuous support and exclude pending beds, lockers and funded walls", [] {
    Layout space;
    space.cuts.push_back({72.01f, 72.04f, 101.1f, 101.14f});
    require(!supportedFootprint(space, {{70, 0, 99}, {74, 2.7f, 104}}, 0) &&
                supportedFootprint(space, {{70, 0, 99}, {71.9f, 2.7f, 104}}, 0),
            "A thin cut was missed or disallowed adjacent sound flooring");
    auto w = small();
    rich(w);
    Id planner = w.dormOwner;
    Money before = total(w);
    rejects([&] { w.commissionFacility(planner, FacilityKind::Office, 1, {0, 3, 14}, 2); });
    rejects([&] { w.proposePartition(planner, 1, {-10, 3, 0}, {10, 3, 0}, true); });
    w.commissionBed(planner, 0, {80, 0, 112});
    rejects([&] { w.commissionFacility(planner, FacilityKind::Locker, 0, {82, 0, 110}, 4); });
    Id storage = w.commissionFacility(planner, FacilityKind::Locker, 0, {80, 0, 132}, 4);
    rejects([&] { w.commissionBed(planner, 0, {84, 0, 139}); });
    rejects([&] { w.proposePartition(planner, 0, {73, 0, 138}, {88, 0, 138}, false); });
    Id wall = w.proposePartition(planner, 0, {70, 0, 160}, {85, 0, 160}, false);
    w.fundStructuralWork(planner, wall);
    rejects([&] { w.commissionFacility(planner, FacilityKind::Office, 0, {78, 0, 154}, 2); });
    require(!w.facilities[w.projects[storage].facility].open && total(w) == before,
            "A reserved locker plot became accessible early or money was created");
    w.validate();
  });
  test("A facility waits for belongings to clear its service plot without recurring wages", [] {
    auto w = small();
    rich(w);
    Id job = w.commissionFacility(w.dormOwner, FacilityKind::Office, 0, {80, 0, 140}, 2);
    auto &p = w.projects[job];
    auto &facility = w.facilities[p.facility];
    builder(w, 2, p.source);
    w.assignBuilder(job, 2);
    place(w, 2, w.facilities[p.source].pos + Vec3{0, 0, 1.6f});
    w.collectMaterials(2, job);
    place(w, 2, facility.pos + Vec3{0, 0, 1.6f});
    w.deliverMaterials(2, job);
    Item goods;
    goods.id = Id(w.items.size());
    goods.kind = ItemKind::Tools;
    goods.owner = w.residents[4].account;
    goods.pos = facility.pos + Vec3{3, 0, 4};
    w.items.push_back(goods);
    p.remaining = 60;
    w.time += 60;
    w.workProject(job, 60);
    require(p.state == ProjectState::Working && p.blocked == "structure.error.contents" &&
                !facility.open && !w.items[goods.id].consumed,
            "Work opened over belongings or silently cleared them");
    Money after = w.accounts[p.escrow].balance;
    w.time += 60;
    w.workProject(job, 60);
    require(w.accounts[p.escrow].balance == after, "Waiting spent more escrow");
    w.items[goods.id].pos = facility.pos + Vec3{8, 0, 4};
    w.time += 60;
    w.workProject(job, 60);
    require(p.state == ProjectState::Completed && p.blocked.empty() && facility.open &&
                w.items[goods.id].owner == goods.owner && !w.items[goods.id].consumed,
            "Cleared facility failed to open or took private property");
    w.validate();
  });
  test("A custom bed waits for a resident to step out of its installation footprint", [] {
    auto w = small();
    rich(w);
    auto quote = w.surveyBed(w.dormOwner, 0, {80, 0, 140});
    auto homes = w.housing.size();
    rejects([&] { w.commissionBed(w.dormOwner, 0, {87, 0, 140}, &quote); });
    require(w.housing.size() == homes && w.housingWorks.empty(), "Bed survey reserved property");
    Id id = w.commissionBed(w.dormOwner, 0, quote.site, &quote);
    auto &job = w.housingWorks[id];
    require(w.accounts[job.escrow].balance == quote.budget && job.workshop == quote.workshop,
            "Bed funding changed the quoted budget or workshop");
    builder(w, 2, job.workshop);
    w.assignHousingWork(2, id);
    place(w, 2, w.facilities[job.workshop].pos + Vec3{0, 0, 1.6f});
    w.housingWorkTick();
    require(job.material != none, "Builder did not buy the contract materials");
    place(w, 2, w.housingWorkDestination(id));
    // While the materials are carried, the worker's destination is the site staging point.
    w.residents[2].activity = Activity::Working;
    w.housingWorkTick();
    require(job.supplied, "Builder did not unload materials at the bed plot");
    Id damaged = job.material;
    w.items[damaged].durability = .1f;
    double work = job.remaining;
    w.time += 60;
    w.housingWorkTick();
    require(job.remaining == work && job.blocked == "structure.error.replacement_materials",
            "A damaged bed shipment did not halt progress");
    w.replaceConstructionMaterials(w.dormOwner, CrewContractKind::Housing, id, 80000);
    place(w, 2, w.housingWorkDestination(id));
    w.housingWorkTick();
    require(job.material != damaged && w.usableConstructionMaterials(job.material),
            "Replacement bed materials did not originate at the workshop");
    place(w, 2, w.housingWorkDestination(id));
    w.residents[2].activity = Activity::Working;
    w.housingWorkTick();
    require(job.supplied, "Builder did not deliver the replacement bed materials");
    place(w, 7, job.site);
    job.remaining = 60;
    w.time += 60;
    w.housingWorkTick();
    require(!w.housing[job.home].active && job.blocked == "structure.error.occupied" &&
                w.near(7, job.site, .1f),
            "Finishing changed a bed or moved a resident before clearance");
    place(w, 7, job.site + Vec3{5, 0, 0});
    w.time += 60;
    w.housingWorkTick();
    require(w.housing[job.home].active && job.state == ProjectState::Completed &&
                job.blocked.empty(),
            "The clear, supported bed did not become usable");
    w.validate();
  });
  test("A partial floor contract survives reload, waits for clearance and can be filled", [] {
    auto w = small();
    rich(w);
    DeckCut opening{71, 79, 139, 147};
    Vec3 middle{75, 3, 143};
    Vec3 below{75, 2, 143}, above{75, 4, 143};
    rejects([&] { w.proposeSlabWork(w.dormOwner, 0, opening, false); });
    rejects([&] { w.proposeSlabWork(w.dormOwner, 1, {-8, 8, -4, 4}, false); });
    rejects([&] { w.proposeSlabWork(w.dormOwner, 1, {70, 70.1f, 139, 147}, false); });
    Id cut = w.proposeSlabWork(w.dormOwner, 1, opening, false);
    rejects([&] { w.proposeSlabWork(w.dormOwner, 1, opening, false); });
    place(w, 7, middle);
    Item belongings;
    belongings.id = Id(w.items.size());
    belongings.pos = {79.19f, 3, 143};
    belongings.owner = w.residents[7].account;
    w.items.push_back(belongings);
    auto inspect = [&](ClearanceKind kind, Id id) {
      auto entries = w.inspectStructuralWork(cut);
      return std::any_of(entries.begin(), entries.end(), [&](const ClearanceEntry &e) {
        return e.kind == kind && e.id == id && e.requiresClearance;
      });
    };
    auto cash = w.accounts[w.dormAccount].balance;
    require(inspect(ClearanceKind::Resident, 7) &&
                inspect(ClearanceKind::Belonging, belongings.id) &&
                w.accounts[w.dormAccount].balance == cash && w.clearPosition(middle),
            "Inspecting a proposal missed a clearance entry or changed the world");
    place(w, 7, {100, 0, 100});
    w.fundStructuralWork(w.dormOwner, cut);
    rejects([&] { w.commissionBed(w.dormOwner, 1, middle); });
    require(w.clearPosition(middle) && w.supportHeight(middle, 3.01f) == 3,
            "A funded opening removed support before the work was complete");
    require(!w.lineOfSight(below, above) && !w.lineOfSight(above, below),
            "A queued proposal allowed vision through solid flooring");
    auto path = std::filesystem::temp_directory_path() / "mega-slab-opening.mdsave";
    w.save(path);
    w = World::load(path);
    auto &job = w.structuralWorks[cut];
    require(job.opening == opening && w.clearPosition(middle), "Pending footprint did not reload");
    Id team = crew(w, job.workshop);
    w.assignStructuralTeam(w.dormOwner, cut, team);
    supply(w, cut);
    attend(w, cut);
    place(w, 7, middle);
    job.remaining = 60;
    w.structuralTick();
    w.advance(60);
    w.structuralTick();
    require(job.blocked == "structure.error.occupied" && w.clearPosition(middle) &&
                w.near(7, middle, .05f),
            "Partial demolition removed support from under an occupant");
    place(w, 7, {100, 0, 100});
    w.advance(10);
    w.structuralTick();
    require(job.blocked == "structure.error.contents" && w.clearPosition(middle) &&
                inspect(ClearanceKind::Belonging, belongings.id),
            "The final site check ignored property displayed by the inspection");
    w.items[belongings.id].pos = {100, 3, 143};
    require(!inspect(ClearanceKind::Belonging, belongings.id),
            "Inspection did not update after the property moved");
    place(w, 7, {65, 3, 143});
    w.travel(7, {86, 3, 143}, TaskKind::None, none);
    place(w, 8, {65, 3, 139});
    w.travel(8, middle, TaskKind::None, none);
    w.advance(10);
    auto before = w.position(7);
    w.structuralTick();
    const auto &detour = w.residents[7].route;
    require(job.state == StructuralState::Completed && detour.size() >= 3 &&
                length(detour.back().p - Vec3{86, 3, 143}) < .05f && w.near(7, before, .05f) &&
                w.residents[8].route.empty() && !w.near(8, middle, .3f),
            "Changed support failed to replan the destination or cancel an unsupported target");
    require(!w.clearPosition(middle) && w.supportHeight(middle, 3.01f) == 0 &&
                w.fireOpening(1, middle) && w.clearPosition({81, 3, 143}),
            "Opening did not change only the selected support or was invisible to smoke");
    require(w.lineOfSight(below, above) && w.lineOfSight(above, below) &&
                !w.clearPosition({79.15f, 3, 143}),
            "Visibility or walking clearance disagreed with the installed opening");
    w.advance(420);
    require(w.near(7, {86, 3, 143}, .05f), "The detour never reached the original destination");
    const auto slabs = w.layout(1).slabs(1);
    require(std::none_of(slabs.begin(), slabs.end(), [&](const Slab &piece) {
              return std::abs(piece.center.x - middle.x) < piece.size.x / 2 &&
                     std::abs(piece.center.z - middle.z) < piece.size.z / 2;
            }),
            "Mesh still covered an unsupported opening");
    rejects([&] { w.commissionFacility(w.dormOwner, FacilityKind::Locker, 1, middle, 1); });
    w.save(path);
    auto loaded = World::load(path);
    require(!loaded.clearPosition(middle) && loaded.floorPlans[1].openings.front() == opening,
            "Finished opening disappeared on reload");
    Id fill = loaded.proposeSlabWork(loaded.dormOwner, 1, opening, true);
    loaded.fundStructuralWork(loaded.dormOwner, fill);
    loaded.assignStructuralTeam(loaded.dormOwner, fill, team);
    supply(loaded, fill);
    finish(loaded, fill);
    require(loaded.floorPlans[1].openings.empty() && loaded.clearPosition(middle) &&
                loaded.supportHeight(middle, 3.01f) == 3 && !loaded.fireOpening(1, middle) &&
                !loaded.lineOfSight(below, above) &&
                total(loaded) == total(w),
            "The rebuild did not restore the slab or preserve money");
    loaded.validate();
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
    std::filesystem::remove(path.string() + ".bak");
  });
  test("A specific response at the disputed home is required for forced relocation", [] {
    auto w = small();
    rich(w);
    Id tenant = 4, planner = w.dormOwner, home = disputedBed(w, tenant);
    w.residents[planner].age = 30;
    w.lives[planner].born = w.time - w.residents[planner].age * 31536000.;
    Id id = w.proposeHomeRemoval(planner, home, 100000);
    auto &p = w.housingWorks[id];
    w.replyHomeRemoval(tenant, id, false);
    rejects([&] { w.beginHomeEviction(planner, id); });
    place(w, tenant, p.site + Vec3{0, 3, 1.2f});
    place(w, planner, p.site + Vec3{1.4f, 3, 1.2f});
    rejects([&] { w.beginHomeEviction(planner, id); });
    place(w, tenant, p.site + Vec3{0, 0, 1.2f});
    place(w, planner, p.site + Vec3{1.4f, 0, 1.2f});
    w.surrender(tenant);
    rejects([&] { w.fundHomeRemoval(planner, id, true); });
    require(w.lineOfSight(w.position(planner) + Vec3{0, 1.4f, 0},
                          w.position(tenant) + Vec3{0, 1.4f, 0}),
            "Eviction fixture put an obstacle between the two residents");
    w.beginHomeEviction(planner, id);
    Id incident = p.evictionIncident;
    require(incident != none && w.incidents[incident].evictionWork == id &&
                !w.incidents[incident].reported && !w.incidents[incident].witnesses.empty(),
            "The attempt needs real testimony rather than an automatic warrant");
    auto cases = w.incidents.size();
    float mood = w.residents[tenant].happiness;
    float regard = w.trust(tenant, planner);
    require(mood < 1 && regard < -.35f, "Coercion did not change the tenant's mood and trust");
    w.beginHomeEviction(planner, id);
    require(p.evictionIncident == incident && w.incidents.size() == cases &&
                w.residents[tenant].happiness == mood && w.trust(tenant, planner) == regard,
            "Repeating the on-site demand duplicated the case or its consequences");
    rejects([&] { w.fundHomeRemoval(planner, id, true); });
    require(p.escrow == none && w.housing[home].tenant == tenant,
            "While the tenant resists, the lease and funds must stay in place");
    w.yieldHomeEviction(tenant, id);
    require(w.homeEvictionReady(id) && !p.consented.contains(tenant),
            "Yielding was treated as ordinary consent");
    auto cash = w.accounts[w.residents[tenant].account].balance;
    w.fundHomeRemoval(planner, id, true);
    require(w.accounts[w.residents[tenant].account].balance == cash + 100000 && p.forced &&
                p.evictionIncident == incident && w.homeRelocationPending(id) &&
                !w.residents[tenant].surrendered && w.housing[home].active,
            "Forced displacement escaped payment, lost its case, or skipped physical departure");
    w.validate();
  });
  test("A witnessed eviction dispute dispatches a warden and preserves its casualty", [] {
    auto w = small();
    rich(w);
    Id tenant = 4, planner = w.dormOwner, guard = 7, home = disputedBed(w, tenant);
    w.residents[planner].age = 30;
    w.lives[planner].born = w.time - w.residents[planner].age * 31536000.;
    Id id = w.proposeHomeRemoval(planner, home, 100000);
    auto &p = w.housingWorks[id];
    w.replyHomeRemoval(tenant, id, false);
    place(w, tenant, p.site + Vec3{0, 0, 1.2f});
    place(w, planner, p.site + Vec3{1.4f, 0, 1.2f});
    place(w, guard, p.site + Vec3{6, 0, 2});
    w.chooseJob(guard, Role::Warden, w.nearestAt(p.site, FacilityKind::Jail));
    w.beginHomeEviction(planner, id);
    Id incident = p.evictionIncident;
    require(w.incidents[incident].reported && w.incidents[incident].suspect == planner &&
                w.hasWarrant(planner) && !w.hasWarrant(tenant),
            "A warden should respond to the witnessed demand, not the tenant's refusal");
    w.wardenRespond(guard);
    require(w.residents[guard].task == TaskKind::Investigate && !w.residents[guard].route.empty() &&
                w.incidents[incident].warden == guard,
            "The warden did not physically travel to the reported dispute");
    w.residents[planner].strength = 60;
    w.residents[tenant].health = 40;
    w.attack(planner, tenant, false);
    require(p.evictionHarm.size() == 1 && p.evictionHarm.front().injury > 0 &&
                p.evictionHarm.front().actor == planner && !p.evictionHarm.front().fatal,
            "Injury from the confrontation was not attributed");
    w.time += 20;
    w.attack(planner, tenant, true);
    require(!w.residents[tenant].alive && p.evictionHarm.front().fatal &&
                w.incidents.back().kind == CrimeKind::Murder &&
                w.incidents.back().evictionWork == id && w.homeRemovalWaitingForTenant(id),
            "Death lost the responsible actor or cleared the site");
    rejects([&] { w.fundHomeRemoval(planner, id, true); });
    require(p.escrow == none && w.housing[home].active,
            "A casualty silently finalized the disputed project");
    auto path = std::filesystem::temp_directory_path() / "mega-eviction-case.mdsave";
    w.save(path);
    auto loaded = World::load(path);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
    require(loaded.incidents[incident].warden == guard &&
                loaded.housingWorks[id].evictionHarm.front().victim == tenant &&
                loaded.housingWorks[id].evictionHarm.front().fatal &&
                loaded.homeRemovalWaitingForTenant(id),
            "Save/load lost enforcement, casualty history, or clearance");
    Vec3 guardStart = loaded.position(guard);
    loaded.advance(loaded.residents[guard].route.back().time - loaded.time + 2);
    require(length(loaded.position(guard) - guardStart) > 2 &&
                loaded.near(guard, loaded.position(planner), 2.5f),
            "The officer did not reach the reported claimant on foot");
    loaded.cancelHomeRemoval(planner, id);
    require(loaded.incidents[incident].evictionWork == id &&
                loaded.housingWorks[id].evictionHarm.front().fatal,
            "Withdrawing the project erased the case");
    loaded.validate();
  });
  test("Reported coercion deters incoming residents while private disputes stay private", [] {
    auto w = small();
    rich(w);
    Id tenant = 4, planner = w.dormOwner, home = disputedBed(w, tenant);
    w.residents[planner].age = 30;
    w.lives[planner].born = w.time - w.residents[planner].age * 31536000.;
    Id job = w.proposeHomeRemoval(planner, home, 100000);
    w.replyHomeRemoval(tenant, job, false);
    Vec3 site = w.housingWorks[job].site;
    place(w, tenant, site + Vec3{0, 0, 1.2f});
    place(w, planner, site + Vec3{1.4f, 0, 1.2f});
    w.beginHomeEviction(planner, job);
    Id incident = w.housingWorks[job].evictionIncident;
    require(!w.incidents[incident].reported, "The intake test needs a private dispute");
    for (auto &r : w.residents)
      r.happiness = .55f;
    w.time += 86400;
    auto reported = w;
    reported.fileCrimeReport(tenant, incident);
    require(reported.incidents[incident].confidence >= .6f, "The report must identify the claimant");
    auto before = w.residents.size();
    w.economyTick();
    reported.economyTick();
    require(w.residents.size() > before && reported.residents.size() == before,
            "Migration ignored the report or reacted to information that was still private");
    reported.validate();
  });
  test("Shop clearance protects collected deliveries and refunds uncollected orders", [] {
    auto w = small();
    rich(w);
    Id buyer = w.player, courier = 7, planner = w.dormOwner;
    Id shop = w.nearest(buyer, FacilityKind::Shop);
    auto &store = w.facilities[shop];
    Id oldOwner = store.owner;
    place(w, buyer, w.accessible(store.pos + Vec3{2.f, 0, 0}));
    place(w, courier, w.accessible(store.pos + Vec3{1.6f, 0, 0}));
    w.residents[courier].age = 30;
    w.lives[courier].born = w.time - w.residents[courier].age * 31536000.;
    w.chooseJob(courier, Role::Courier, shop);
    w.pay(0, w.residents[buyer].account, 1000000, "test-order-capital");
    Id inTransit = w.order(buyer, shop, ItemKind::Food);
    w.assignDelivery(inTransit, courier);
    place(w, courier, store.pos + Vec3{1.6f, 0, 0});
    w.pickup(inTransit, courier);
    Id waiting = w.order(buyer, shop, ItemKind::Food);
    Id work = w.proposeProject(planner, shop, true, 100000);
    for (Id resident : w.projects[work].affected)
      w.consentProject(work, resident);
    rejects([&] { w.fundProject(work, planner); });
    require(store.open && store.owner == oldOwner &&
                w.orders[inTransit].state == OrderState::ToCustomer,
            "Funding moved a seller's title while a delivery was still in transit");
    place(w, courier, w.position(buyer));
    w.deliver(inTransit, courier);
    Money balance = w.accounts[w.residents[buyer].account].balance;
    const auto &uncollected = w.orders[waiting];
    w.fundProject(work, planner);
    require(!store.open && uncollected.state == OrderState::Cancelled &&
                w.accounts[uncollected.escrow].balance == 0 &&
                w.accounts[w.residents[buyer].account].balance >=
                    balance + uncollected.price + uncollected.deliveryFee &&
                w.items[w.orders[inTransit].item].carrier == buyer &&
                w.facilityDemolitionHold(work) == nullptr,
            "Demolition closure did not settle the orders and preserve the real delivery");
    w.validate();
  });
  test("Manual residents cannot be conscripted into a crew and a player can voluntarily join", [] {
    auto w = small();
    rich(w);
    Id p = partition(w);
    Id shop = w.structuralWorks[p].workshop;
    builder(w, 2, shop);
    builder(w, 3, shop);
    Id t = w.createConstructionTeam(2, shop, 2);
    w.residents[3].automatic = false;
    rejects([&] { w.recruitConstructionWorker(2, t, 3); });
    w.recruitConstructionWorker(3, t, 3);
    require(w.constructionTeams[t].members.contains(3), "Voluntary crew join failed");
    w.removeConstructionWorker(3, t, 3);
    require(!w.constructionTeams[t].members.contains(3), "Worker could not resign from team");
  });
  test("A tenant who also owns their bed must accept both the property buyout and moving offer",
       [] {
         auto w = small();
         rich(w);
         Id home = w.residentHomes[4];
         w.housing[home].owner = w.residents[4].account;
         w.residents[4].automatic = true;
         Id p = w.proposeHomeRemoval(w.dormOwner, home, 100000);
         w.reviseHomeRemoval(w.dormOwner, p, 100000, 0);
         rejects([&] { w.fundHomeRemoval(w.dormOwner, p); });
         require(!w.housingWorks[p].consented.contains(4),
                 "Tenant consent bypassed ownership rights");
       });

  test("Ladder landing entrants retreat physically to let descending traffic pass", [] {
    auto w = small();
    auto l = w.layout();
    Vec3 upper = l.ladder(1, 4.6f), entry = l.ladder(1, 3), bottom = l.ladder(1, 0);
    place(w, 2, upper);
    place(w, 3, entry);
    auto &a = w.residents[2];
    auto &b = w.residents[3];
    a.route = {{upper, w.time}, {bottom, w.time + 1000}, {l.landing(1, 0), w.time + 1100}};
    a.activity = Activity::Walking;
    b.route = {{l.landing(1, 3), w.time - 1},
               {entry, w.time},
               {bottom, w.time + 1000},
               {l.landing(1, 0), w.time + 1100}};
    b.activity = Activity::Walking;
    w.focus(1);
    w.moveCrowd(48 * 5);
    require(w.position(2).y < 1 && w.position(3).y < 2, "Landing entrant deadlocked the ladder");
  });

  test("Whole-floor clearance prepares separate protected offers without paying or removing "
       "property",
       [] {
         auto w = small();
         rich(w);
         Id p = w.proposeFloorChange(w.dormOwner, 1, false);
         auto cash = w.accounts[w.dormAccount].balance;
         auto impact = w.inspectStructuralWork(p);
         require(std::any_of(impact.begin(), impact.end(), [&](const ClearanceEntry &e) {
                   return e.kind == ClearanceKind::Bed && e.requiresClearance &&
                          w.housing[e.id].tenant != none && w.housing[e.id].owner != none;
                 }) &&
                     std::any_of(impact.begin(), impact.end(), [](const ClearanceEntry &e) {
                       return e.kind == ClearanceKind::Ladder && !e.requiresClearance;
                     }),
                 "The review did not identify occupied property and preserved access");
         int homes = 0;
         for (const auto &h : w.housing)
           if (h.floor == 1 && h.active)
             ++homes;
         w.planFloorClearance(w.dormOwner, p);
         require(int(w.housingWorks.size()) == homes, "Clearance missed housing claims");
         auto count = w.housingWorks.size();
         w.planFloorClearance(w.dormOwner, p);
         require(w.housingWorks.size() == count, "Duplicate clearance claims");
         require(w.accounts[w.dormAccount].balance == cash && w.floorPlans[1].deck,
                 "Preparing offers spent money or erased a floor");
         rejects([&] { w.fundStructuralWork(w.dormOwner, p); });
         w.validate();
       });
  test("Cancelled material crates require actual collection and workshop return for a single "
       "buyback",
       [] {
         auto w = small();
         rich(w);
         Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
         w.fundStructuralWork(w.dormOwner, p);
         w.assignStructuralTeam(w.dormOwner, p, t);
         supply(w, p);
         auto &j = w.structuralWorks[p];
         w.cancelStructuralWork(w.dormOwner, p);
         auto stock = w.facilities[j.workshop].stock;
         place(w, 2, {150, 0, 130});
         rejects([&] { w.collectStructuralSalvage(2, p); });
         place(w, 2, w.items[j.material].pos);
         w.collectStructuralSalvage(2, p);
         rejects([&] { w.returnStructuralSalvage(2, p); });
         place(w, 2, w.facilities[j.workshop].pos + Vec3{1.6f, 0, 0});
         auto cash = w.accounts[j.payer].balance;
         w.returnStructuralSalvage(2, p);
         require(w.accounts[j.payer].balance == cash + 80000 &&
                     w.facilities[j.workshop].stock == stock + 4 && w.items[j.material].consumed,
                 "Buyback did not return real stock and money");
         rejects([&] { w.returnStructuralSalvage(2, p); });
         w.validate();
       });
  test("Foremen can resign with a real replacement, and an empty crew releases its contract", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    w.removeConstructionWorker(2, t, 2);
    require(w.constructionTeams[t].foreman == 3, "No replacement foreman");
    w.removeConstructionWorker(3, t, 3);
    require(w.structuralWorks[p].state == StructuralState::Funded &&
                w.structuralWorks[p].team == none,
            "Empty team retained work");
    rejects([&] { w.recruitConstructionWorker(3, t, 3); });
    w.validate();
  });
  test("Unrelated ladder traffic cannot indefinitely block a distant partition's completion", [] {
    auto w = small();
    rich(w);
    Id p = partition(w), t = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, t);
    supply(w, p);
    auto a = w.layout().ladder(1, 4.6f);
    place(w, 9, a);
    w.residents[9].route = {{a, w.time},
                            {w.layout().ladder(1, 0), w.time + 1000000},
                            {w.layout().landing(1, 0), w.time + 1100000},
                            {Vec3{8, 0, 8}, w.time + 1200000}};
    w.residents[9].activity = Activity::Walking;
    finish(w, p);
    require(w.interiorWalls[0].active, "Unrelated traffic prevented construction");
  });

  test("An angled wall requires real funded labor and uses its actual thin footprint", [] {
    auto w = small();
    rich(w);
    Id p = w.proposePartition(w.dormOwner, 0, {70, 0, 100}, {78, 0, 108}, false);
    Id team = crew(w, w.structuralWorks[p].workshop);
    require(w.clearPosition({72, 0, 102}), "Proposal built an unfunded wall");
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, team);
    supply(w, p);
    auto wall = w.wallSegments(w.interiorWalls[w.structuralWorks[p].wall]);
    for (Id worker : w.constructionTeams[team].members) {
      Vec3 stand = w.structuralDestination(worker, p);
      require(std::none_of(wall.begin(), wall.end(),
                           [&](const Obstacle &segment) { return overlaps(stand, segment, 1.1f); }),
              "An assigned position obstructs installation of the planned wall");
    }
    finish(w, p);
    require(!w.clearPosition({72, 0, 102}), "Diagonal wall has no collision");
    require(w.clearPosition({70.5f, 0, 107}), "Diagonal wall blocks its whole enclosing rectangle");
    require(!w.lineOfSight({71, 1.4f, 104}, {74, 1.4f, 101}), "Sight passes through angled wall");
    auto route = w.floorPath({70.5f, 0, 107}, {77, 0, 107.5f});
    require(!route.empty(), "Navigation could not go around angled wall");
    w.validate();
  });
  test("An angled doorway stays open to people and sight", [] {
    auto w = small();
    rich(w);
    Id p = w.proposePartition(w.dormOwner, 0, {70, 0, 100}, {78, 0, 108}, true);
    Id team = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, team);
    supply(w, p);
    finish(w, p);
    Vec3 n = normalized(Vec3{-1, 0, 1}), mid{74, 0, 104};
    require(w.clearPosition(mid), "Angled doorway filled by a broad-phase box");
    require(w.lineOfSight(mid - n * 2 + Vec3{0, 1.4f, 0}, mid + n * 2 + Vec3{0, 1.4f, 0}),
            "Angled doorway blocked sight");
    Vec3 moved = w.moveCapsule(0, mid - n, n * 2, false);
    require(length(moved - (mid + n)) < .05f, "Capsule cannot traverse angled doorway");
    w.validate();
  });
  test("Capsules cannot cross a diagonal solid wall or deepen an existing overlap", [] {
    auto w = small();
    InteriorWall wall{
        Id(w.interiorWalls.size()), w.dormAccount, 0, {70, 0, 100}, {78, 0, 108}, false, true};
    w.interiorWalls.push_back(wall);
    w.invalidateGeometry(0);
    Vec3 n = normalized(Vec3{-1, 0, 1}), mid{74, 0, 104};
    auto moved = w.moveCapsule(0, mid - n, n * 3, false);
    require(dot(moved - mid, n) < -.3f, "Capsule penetrated diagonal wall");
    Vec3 inside = mid + n * .1f;
    auto retreat = w.moveCapsule(0, inside, n * .5f, false);
    require(dot(retreat - mid, n) > .3f, "Overlapped capsule could not leave wall");
    auto deeper = w.moveCapsule(0, inside, n * -.08f, false);
    require(length(deeper - inside) < .001f, "Existing contact let a body deepen overlap");
  });
  test("Reversed diagonal endpoints preserve doorway geometry through save and reload", [] {
    auto w = small();
    rich(w);
    Id p = w.proposePartition(w.dormOwner, 0, {78, 0, 108}, {70, 0, 100}, true);
    Id team = crew(w, w.structuralWorks[p].workshop);
    w.fundStructuralWork(w.dormOwner, p);
    w.assignStructuralTeam(w.dormOwner, p, team);
    supply(w, p);
    finish(w, p);
    auto path = std::filesystem::temp_directory_path() / "mega-angled-room.mdsave";
    w.save(path);
    auto v = World::load(path);
    require(v.clearPosition({74, 0, 104}) && !v.clearPosition({71, 0, 101}),
            "Saved angle or doorway was lost");
    v.validate();
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
