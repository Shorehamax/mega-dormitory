#include "mega/world.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <numeric>
using namespace mega;
namespace {
int passed = 0, failed = 0;
constexpr double year = 365. * 86400;
void require(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
template <class F> void rejects(F fn) {
  bool rejected = false;
  try {
    fn();
  } catch (const std::exception &) {
    rejected = true;
  }
  require(rejected, "Invalid lifecycle action accepted");
}
void test(const char *name, const std::function<void()> &fn) {
  try {
    fn();
    ++passed;
    std::cout << "PASS " << name << '\n';
  } catch (const std::exception &e) {
    ++failed;
    std::cerr << "FAIL " << name << ": " << e.what() << '\n';
  }
}
void place(World &w, Id id, Vec3 p) {
  auto &r = w.residents[id];
  r.pos = p;
  r.route.clear();
  ++r.routeVersion;
  r.activity = Activity::Idle;
  r.task = TaskKind::None;
  w.crowd.erase(id);
}
World small() {
  Config c;
  c.population = 20;
  c.floors = 20;
  c.mode = Mode::Cheat;
  c.accidentRate = c.fertility = 0;
  auto w = World::generate(c);
  for (const auto &road : w.roads)
    w.activateRoad(road.id, false);
  while (!w.events.empty())
    w.events.pop();
  w.nextLifecycleAt = w.lastLifecycleDay = -1;
  w.time = 10 * 3600;
  for (auto &r : w.residents) {
    w.clockOut(r.id);
    w.leaveQueue(r.id);
    r.automatic = false;
    r.role = Role::Unemployed;
    r.jobSite = r.employer = none;
    r.hunger = r.thirst = .1f;
    r.energy = r.hygiene = r.happiness = 1;
    r.health = 100;
    r.bladder = 0;
    r.needsAt = w.time;
    r.age = 30;
    place(w, r.id, {100 + float(r.id) * 2, 0, 100});
    w.lives[r.id].born = w.time - 30 * year;
    w.lives[r.id].wantsChildren = true;
    if (r.outfit != none)
      w.items[r.outfit].cleanliness = 1;
  }
  for (auto &f : w.facilities) {
    f.queue.clear();
    f.serving.clear();
  }
  w.crowd.clear();
  return w;
}
void pair(World &w, Id a = 0, Id b = 1) {
  w.residents[a].sex = 0;
  w.residents[b].sex = 1;
  w.lives[a].partner = b;
  w.lives[b].partner = a;
  place(w, a, {100, 0, 100});
  place(w, b, {101, 0, 100});
  auto lo = std::min(a, b), hi = std::max(a, b);
  Relationship bond;
  bond.a = lo;
  bond.b = hi;
  bond.trust = .8f;
  bond.lastTalk = -3600;
  w.relationships[(std::uint64_t(lo) << 32) | std::uint32_t(hi)] = bond;
}
void pregnant(World &w, double due = -1, Id mother = 0, Id father = 1) {
  pair(w, mother, father);
  w.lives[mother].pregnantUntil = due < 0 ? w.time : due;
  w.lives[mother].pregnancyFather = father;
}
void conserved(const World &w) {
  require(std::accumulate(w.accounts.begin(), w.accounts.end(), Money(0),
                          [](Money total, const Account &a) { return total + a.balance; }) == 0,
          "Lifecycle created money");
  w.validate();
}
std::filesystem::path slot(const char *name) {
  return std::filesystem::temp_directory_path() / name;
}
Id add(World &w, Id who, ItemKind kind) {
  Item i;
  i.id = Id(w.items.size());
  i.owner = w.residents[who].account;
  i.carrier = who;
  i.kind = kind;
  i.pos = w.position(who);
  w.items.push_back(i);
  w.residents[who].items.push_back(i.id);
  return i.id;
}
void group(World &w) {
  pair(w);
  w.lives[0].partner = w.lives[1].partner = none;
  Id h = w.createHousehold(0);
  w.inviteHousehold(0, 1);
  w.acceptHousehold(1, h);
}
Id localCareFacility(World &w, FacilityKind kind) {
  Id id = w.nearest(0, kind);
  auto &f = w.facilities.at(id);
  f.opensAt = 0;
  f.openHours = 24;
  f.open = f.publicAccess = true;
  f.staffNeeded = 1;
  f.stock = 10;
  f.price = 500;
  w.chooseJob(3, f.staffRole, id);
  auto &staff = w.residents[3];
  staff.routine.shiftStart = 0;
  staff.routine.shiftHours = 24;
  staff.routine.daysOff = 0;
  place(w, 3, f.pos + Vec3{0, 0, -1.6f});
  w.clockIn(3);
  require(w.operational(id), "The real service has no working employee");
  return id;
}
} // namespace
int main() {
  test("New worlds retain exact native ages and deterministic sex without family invention", [] {
    auto w = small();
    require(w.lives.size() == w.residents.size(), "Missing lifecycle records");
    for (const auto &r : w.residents) {
      const auto &l = w.lives.at(r.id);
      require(r.sex == 0 || r.sex == 1, "Sex is not initialized");
      require(l.partner == none && l.mother == none && l.father == none && l.pregnantUntil < 0,
              "Generated relatives or pregnancies without actors");
      require(int((w.time - l.born) / year) == r.age, "Birth clock does not preserve age");
    }
    conserved(w);
  });
  test("Rebuilding lifecycle fills missing legacy records without minting families or cash", [] {
    auto w = small();
    w.lives.clear();
    w.residents[0].age = 47;
    w.residents[0].sex = -1;
    auto money = w.internalMoney();
    auto rng = w.rng;
    w.rebuildLifecycle();
    require(w.lives.at(0).born == w.time - 47 * year && w.residents[0].sex >= 0,
            "Legacy age or deterministic sex lost");
    require(w.internalMoney() == money && w.rng == rng, "Migration spent money or replayed RNG");
    conserved(w);
  });
  test("Delivery requires an actual due pregnancy and a living present mother", [] {
    auto w = small();
    rejects([&] { w.deliverBirth(0); });
    pregnant(w, w.time + 60);
    rejects([&] { w.deliverBirth(0); });
    require(w.residents.size() == 20, "Premature child created");
    w.lives[0].pregnantUntil = w.time;
    w.residents[0].present = false;
    rejects([&] { w.deliverBirth(0); });
  });
  test("Birth creates permanent localized zero-cash identity and no free property or items", [] {
    auto w = small();
    pregnant(w);
    auto money = w.internalMoney();
    auto itemCount = w.items.size(), homeCount = w.housing.size(), old = w.residents.size();
    auto child = w.deliverBirth(0);
    require(child == Id(old) && w.residents.size() == old + 1 && w.names.size() == old + 1 &&
                w.residentHomes.size() == old + 1,
            "Birth did not extend all identity collections");
    const auto &r = w.residents.at(child);
    const auto &l = w.lives.at(child);
    require(r.age == 0 && r.alive && r.present && r.automatic && r.role == Role::Unemployed &&
                w.accounts.at(r.account).balance == 0 && w.internalMoney() == money,
            "Newborn started as adult or acquired phantom capital");
    require(l.mother == 0 && l.father == 1 && l.born == w.time && w.births == 1,
            "Permanent parental identity or actual birth time lost");
    require(w.lives[0].pregnantUntil < 0 && w.lives[0].pregnancyFather == none,
            "Completed pregnancy left active");
    require(!w.names[child].en.empty() && !w.names[child].fr.empty() && !w.names[child].zh.empty(),
            "Newborn lacks localized identity");
    require(w.housing.size() == homeCount && w.items.size() == itemCount && r.items.empty(),
            "Birth created unpurchased property or possessions");
    conserved(w);
  });
  test("Newborn occupies supported geometry apart from existing bodies", [] {
    auto w = small();
    pregnant(w);
    auto child = w.deliverBirth(0);
    auto p = w.position(child);
    int floor = std::clamp(int(std::floor(p.y / 3)), 0, w.config.floors - 1);
    require(w.layout(floor).supported(p), "Newborn spawned outside supported floor");
    for (Id id = 0; id < child; ++id)
      require(length(p - w.position(id)) >= .44f, "Newborn overlaps an existing resident");
    conserved(w);
  });
  test("Pregnancy records conception father even after partnership separation", [] {
    auto w = small();
    pregnant(w);
    w.endPartnership(0);
    require(w.lives[0].pregnantUntil == w.time && w.lives[0].pregnancyFather == 1,
            "Separation erased a conceived child's parent");
    auto child = w.deliverBirth(0);
    require(w.lives.at(child).father == 1 && w.lives[0].partner == none &&
                w.lives[1].partner == none,
            "Birth guessed father from a later relationship");
    conserved(w);
  });
  test("Historical parent links survive death and emigration", [] {
    auto w = small();
    pregnant(w);
    auto child = w.deliverBirth(0);
    w.kill(1);
    require(w.lives.at(child).father == 1 && !w.residents[1].alive,
            "Death erased historical kinship");
    place(w, 0, w.layout(0).entrance());
    w.depart(0);
    require(w.lives.at(child).mother == 0 && !w.residents[0].present,
            "Emigration erased historical kinship");
    conserved(w);
  });
  test("Maternal death cancels pending birth without erasing history or minting child", [] {
    auto w = small();
    pregnant(w, w.time + 60);
    w.kill(0);
    require(w.lives[0].pregnantUntil < 0 && w.lives[1].partner == none,
            "Dead mother retained live pregnancy or reciprocal partner");
    w.advance(3600);
    require(w.residents.size() == 20 && w.births == 0, "Dead mother delivered later");
    conserved(w);
  });
  test("Maternal emigration cancels native birth and preserves migration outflow", [] {
    auto w = small();
    pregnant(w, w.time + 60);
    auto cash = w.accounts[w.residents[0].account].balance;
    auto money = w.internalMoney();
    place(w, 0, w.layout(0).entrance());
    w.depart(0);
    require(w.lives[0].pregnantUntil < 0 && w.lives[1].partner == none,
            "Departed mother retained live pregnancy or partner");
    w.advance(3600);
    require(w.births == 0 && w.internalMoney() == money - cash,
            "Departure minted a child or money");
    conserved(w);
  });
  test("Birth waits safely while the mother is unsupported, falling or climbing", [] {
    for (int blocked = 0; blocked < 3; ++blocked) {
      auto w = small();
      pregnant(w);
      auto due = w.lives[0].pregnantUntil;
      if (blocked == 0)
        place(w, 0, {w.layout(0).halfWidth() + 100, 0, 100});
      else if (blocked == 1)
        w.looseBodies[0] = {};
      else
        w.residents[0].ladder = 0;
      require(w.deliverBirth(0) == none && w.residents.size() == 20,
              "Unsupported or climbing mother produced a floating newborn");
      w.lifecycleTick();
      require(w.lives[0].pregnantUntil == due && w.lives[0].nextBirthAttempt == w.time + 3600 &&
                  w.residents.size() == 20,
              "Deferral erased original due date or lacked a bounded retry");
      w.residents[0].ladder = -1;
      w.looseBodies.erase(0);
      place(w, 0, {100, 0, 100});
      auto path = slot("mega-lifecycle-deferred.mdsave");
      w.save(path);
      auto loaded = World::load(path);
      require(loaded.lives[0].pregnantUntil == due &&
                  loaded.lives[0].nextBirthAttempt == w.time + 3600,
              "Deferred delivery clock changed on reload");
      loaded.advance(3599);
      require(loaded.births == 0, "Deferred retry delivered early");
      loaded.advance(2);
      require(loaded.births == 1 && loaded.residents.size() == 21 &&
                  loaded.lives[0].nextBirthAttempt == 0 && loaded.lives[0].pregnantUntil < 0,
              "Grounded mother did not deliver exactly once on real retry");
      conserved(loaded);
    }
  });
  test("Native save reload retains one exact pregnancy deadline and permanent names", [] {
    auto w = small();
    pregnant(w, w.time + 1800);
    w.lifecycleTick();
    auto path = slot("mega-lifecycle-pregnancy.mdsave");
    w.save(path);
    auto loaded = World::load(path);
    require(loaded.lives.at(0).pregnantUntil == w.lives.at(0).pregnantUntil &&
                loaded.lives.at(0).pregnancyFather == 1,
            "Pregnancy changed on reload");
    w.advance(1801);
    loaded.advance(1801);
    require(w.births == 1 && loaded.births == 1 && w.residents.size() == loaded.residents.size(),
            "Scheduled birth missing or duplicated across reload");
    Id child = Id(w.residents.size() - 1);
    require(w.lives.at(child).born == loaded.lives.at(child).born &&
                w.lives.at(child).born == w.time - 1 &&
                w.names[child].en == loaded.names[child].en &&
                w.names[child].fr == loaded.names[child].fr &&
                w.names[child].zh == loaded.names[child].zh,
            "Birth deadline or localized identity changed during continuation");
    loaded.advance(3600);
    require(loaded.births == 1, "A stale lifecycle event duplicated birth");
    conserved(w);
    conserved(loaded);
  });
  test("Large birth cohort safely expands actor collections beyond their old capacity", [] {
    auto w = small();
    auto cash = w.internalMoney();
    for (int n = 0; n < 70; ++n) {
      pregnant(w);
      auto child = w.deliverBirth(0);
      require(child == 20 + n && w.lives.at(child).mother == 0 && w.lives.at(child).father == 1 &&
                  w.residents[child].age == 0,
              "Expanded birth cohort corrupted IDs or parent links");
    }
    require(w.residents.size() == 90 && w.births == 70 && w.internalMoney() == cash,
            "Birth cohort count or money drifted");
    conserved(w);
  });
  test("Adult partnership proposal requires explicit acceptance by a manual resident", [] {
    auto w = small();
    pair(w);
    w.lives[0].partner = w.lives[1].partner = none;
    w.proposePartnership(0, 1);
    require(w.lives[0].partner == none && w.lives[1].partner == none && w.lives[1].proposedBy == 0,
            "Proposal forced a partnership");
    w.acceptPartnership(1);
    require(w.lives[0].partner == 1 && w.lives[1].partner == 0 && w.partnerships == 1,
            "Acceptance did not create reciprocal stable partnership");
    w.endPartnership(1);
    require(w.lives[0].partner == none && w.lives[1].partner == none,
            "Separation left one-sided partnership");
    conserved(w);
  });
  test("Minors, distant contacts and already partnered actors cannot be forced into a pair", [] {
    auto w = small();
    pair(w);
    w.lives[0].partner = w.lives[1].partner = none;
    w.residents[1].age = 17;
    w.lives[1].born = w.time - 17 * year;
    rejects([&] { w.proposePartnership(0, 1); });
    w.residents[1].age = 30;
    w.lives[1].born = w.time - 30 * year;
    place(w, 1, {130, 0, 100});
    rejects([&] { w.proposePartnership(0, 1); });
    pair(w);
    rejects([&] { w.proposePartnership(0, 1); });
  });
  test("Parent-child and sibling kin cannot form partnerships", [] {
    auto w = small();
    pair(w);
    w.lives[0].partner = w.lives[1].partner = none;
    w.lives[1].mother = 0;
    rejects([&] { w.proposePartnership(0, 1); });
    w.lives[1].mother = 2;
    w.lives[0].mother = 2;
    rejects([&] { w.proposePartnership(0, 1); });
  });
  test("Expired or withdrawn proposals cannot be accepted", [] {
    auto w = small();
    pair(w);
    w.lives[0].partner = w.lives[1].partner = none;
    w.proposePartnership(0, 1);
    w.time = w.lives[1].proposalUntil + 1;
    rejects([&] { w.acceptPartnership(1); });
    require(w.lives[0].partner == none && w.lives[1].partner == none,
            "Expired consent still created a partnership");
  });
  test("Family planning changes only future conceptions and cannot cancel a real pregnancy", [] {
    auto w = small();
    pregnant(w, w.time + 60);
    w.setFamilyPlanning(0, false);
    require(!w.lives[0].wantsChildren && w.lives[0].pregnantUntil == w.time + 60,
            "Future planning erased active pregnancy");
    w.residents[2].age = 10;
    w.lives[2].born = w.time - 10 * year;
    rejects([&] { w.setFamilyPlanning(2, true); });
  });
  test("Disabled fertility never invents a pregnancy during daily continuation", [] {
    auto w = small();
    pair(w);
    w.config.fertility = 0;
    for (int i = 0; i < 100; ++i) {
      w.nextLifecycleAt = -1;
      w.lifecycleTick();
      w.time += 86400;
    }
    require(w.lives[0].pregnantUntil < 0 && w.births == 0, "Disabled fertility still conceived");
  });
  test("Automatic partners need repeated real contact while manual partners retain consent", [] {
    auto w = small();
    pair(w);
    w.lives[0].partner = w.lives[1].partner = none;
    w.residents[0].automatic = w.residents[1].automatic = true;
    w.residents[0].aggression = w.residents[1].aggression = .1f;
    auto &bond = w.relationships.at(1);
    bond.conversations = 2;
    w.familySocial(0, 1);
    require(w.lives[0].partner == none, "Pair formed before repeated contact");
    bond.conversations = 3;
    place(w, 1, {130, 0, 100});
    w.familySocial(0, 1);
    require(w.lives[0].partner == none, "Distant friendship counted as current contact");
    place(w, 1, {101, 0, 100});
    w.residents[1].automatic = false;
    w.familySocial(0, 1);
    require(w.lives[0].partner == none && w.lives[1].partner == none,
            "Autonomy overrode a manual resident's consent");
    w.residents[1].automatic = true;
    w.familySocial(0, 1);
    require(w.lives[0].partner == 1 && w.lives[1].partner == 0,
            "Repeated willing nearby partners did not form native partnership");
    conserved(w);
  });
  test("Conception respects consent, compatible sex, location and health before actual pregnancy",
       [] {
         auto w = small();
         pair(w);
         w.config.fertility = 10;
         auto blocked = [&] {
           auto state = w.rng;
           w.lastLifecycleDay = -1;
           w.lives[0].nextConception = 0;
           w.lifecycleTick();
           require(w.lives[0].pregnantUntil < 0 && w.rng == state,
                   "Ineligible conception consumed a fertility roll or created pregnancy");
         };
         w.lives[1].wantsChildren = false;
         blocked();
         w.lives[1].wantsChildren = true;
         w.residents[1].sex = 0;
         blocked();
         w.residents[1].sex = 1;
         place(w, 1, {101, 6, 100});
         blocked();
         place(w, 1, {220, 0, 100});
         blocked(); // Same-floor partners still need an actual nearby meeting.
         place(w, 1, {101, 0, 100});
         InteriorWall wall{Id(w.interiorWalls.size()), w.dormAccount, 0,   {100.5f, 0, 98},
                           {100.5f, 0, 102},           false,         true};
         w.interiorWalls.push_back(wall);
         w.invalidateGeometry(0);
         require(!w.lineOfSight(w.position(0) + Vec3{0, 1.4f, 0}, w.position(1) + Vec3{0, 1.4f, 0}),
                 "Conception obstruction fixture has no actual wall");
         blocked(); // Proximity through a solid wall is not contact.
         w.interiorWalls.back().active = false;
         w.invalidateGeometry(0);
         w.residents[0].health = 64;
         blocked();
         w.residents[0].health = 100;
         w.residents[0].hunger = .81f;
         blocked();
         w.residents[0].hunger = .1f;
         w.residents[0].thirst = .81f;
         blocked();
         w.residents[0].thirst = .1f;
         for (int n = 0; n < 2000 && w.lives[0].pregnantUntil < 0; ++n) {
           w.lastLifecycleDay = -1;
           w.lives[0].nextConception = 0;
           w.lifecycleTick();
         }
         require(w.lives[0].pregnantUntil == w.time + 280 * 86400 &&
                     w.lives[0].pregnancyFather == 1,
                 "Eligible deterministic conception did not record actual parents and gestation");
         auto path = slot("mega-lifecycle-conception.mdsave");
         w.save(path);
         auto loaded = World::load(path);
         require(loaded.lives[0].pregnantUntil == w.lives[0].pregnantUntil &&
                     loaded.lives[0].pregnancyFather == 1 && loaded.rng == w.rng,
                 "Saving replayed conception or lost due date");
         conserved(loaded);
       });
  test("Age boundary follows saved birth clock rather than integer snapshots", [] {
    auto w = small();
    w.residents[2].age = 5;
    w.lives[2].born = w.time - 6 * year + 10;
    w.lifecycleTick();
    require(w.residents[2].age == 5, "Birthday advanced too early");
    w.advance(11);
    require(w.residents[2].age == 6, "Birthday did not advance age for school eligibility");
    auto path = slot("mega-lifecycle-birthday.mdsave");
    w.save(path);
    auto loaded = World::load(path);
    require(loaded.lives[2].born == w.lives[2].born && loaded.residents[2].age == 6,
            "Birthday clock lost across reload");
    conserved(loaded);
  });
  test("Guardianship needs consent and a real meeting; acceptance never transfers parentage or property", [] {
    auto w = small();
    pregnant(w);
    auto child = w.deliverBirth(0);
    require(child != none && w.guardianOf(child) == 0, "Birth did not establish a guardian");
    auto home = w.residentHomes[child];
    auto cash = w.internalMoney();
    Vec3 childPosition = w.position(child);
    rejects([&] { w.offerGuardianship(1, child, 0); });
    rejects([&] { w.acceptGuardianship(1, child); });
    w.offerGuardianship(0, child, 1);
    require(w.guardianOf(child) == 0, "Offer transferred authority before consent");
    auto path = slot("mega-guardian-offer.mdsave");
    w.save(path);
    auto loaded = World::load(path);
    place(loaded, 1, {140, 0, 100});
    rejects([&] { loaded.acceptGuardianship(1, child); });
    place(loaded, 1, w.position(1));
    loaded.acceptGuardianship(1, child);
    const auto &life = loaded.lives.at(child);
    require(loaded.guardianOf(child) == 1 && life.mother == 0 && life.father == 1 &&
                loaded.internalMoney() == cash && loaded.residentHomes[child] == home &&
                length(loaded.position(child) - childPosition) < .001f &&
                life.guardianCandidate == none,
            "Consent changed kinship, money, a bed, or position");
    conserved(loaded);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("A young child waits for a caregiver while needs continue, then gains school and adult choices", [] {
    auto w = small();
    auto &r = w.residents[2];
    auto &life = w.lives[2];
    r.age = 5;
    r.automatic = true;
    r.strength = 2;
    r.hunger = .55f;
    r.thirst = .65f;
    life.mother = life.guardian = 0;
    life.born = w.time - 6 * year + 10;
    auto where = w.position(2);
    r.needsAt = w.time - 3600;
    auto preview = w.dailyPlan(2);
    require(preview.steps[int(DailyNeed::Water)].reason == "family.waiting_care",
            "Young child predicted a paid water visit");
    w.decide(2, false);
    require(r.route.empty() && r.queuedAt == none && length(w.position(2) - where) < .001f &&
                std::abs(r.thirst - .73f) < .001f && !w.educationDecision(2),
            "Young child ran an adult errand or lost its need clock");
    w.ensureLifecycleTick();
    w.advance(11);
    require(r.age == 6 && r.routine.sleepStart == 21 && r.routine.sleepHours == 10 &&
                r.strength > 2 && w.guardianOf(2) == 0 &&
                w.dailyPlan(2).steps[int(DailyNeed::Water)].reason != "family.waiting_care",
            "The scheduled school-age transition did not change the routine");
    r.age = 17;
    life.born = w.time - 18 * year + 5;
    w.nextLifecycleAt = -1;
    w.ensureLifecycleTick();
    w.advance(6);
    require(r.age == 18 && r.routine.sleepHours == 8 && w.guardianOf(2) == none &&
                life.guardian == none && life.mother == 0,
            "Coming of age left an active guardian or erased parentage");
    conserved(w);
  });
  test("A guardian walks with a newborn to a staffed meal and pays exactly once after reload", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    Id cafe = localCareFacility(w, FacilityKind::Food);
    Vec3 entrance = w.serviceApproach(cafe);
    place(w, child, w.accessible(entrance + Vec3{0, 0, 8}));
    Vec3 before = w.position(child);
    place(w, 0, w.accessible(before + Vec3{0, 0, 8}));
    w.residents[child].hunger = .82f;
    Id wallet = w.residents[0].account;
    Id till = w.operatingAccount(cafe);
    w.pay(w.dormAccount, wallet, w.householdReserve(0) + 1000, "test-care-budget");
    Money payerBefore = w.accounts[wallet].balance, tillBefore = w.accounts[till].balance;
    rejects([&] { w.startDependentVisit(0, child); });
    w.setDependentFunding(0, child, true);
    rejects([&] { w.setDependentFunding(1, child, true); });
    w.startDependentVisit(0, child);
    require(w.residents[0].task == TaskKind::DependentVisit &&
                w.residents[child].route.empty() && w.facilities[cafe].stock == 10,
            "Child or stock moved before the caregiver arrived");
    auto path = slot("mega-funded-care.mdsave");
    w.save(path);
    auto loaded = World::load(path);
    loaded.advance(900);
    require(loaded.residents[child].hunger < .4f && loaded.residents[child].queuedAt == none &&
                loaded.lives.at(child).careEscort == none && loaded.facilities[cafe].stock == 9 &&
                loaded.accounts[wallet].balance == payerBefore - 500 &&
                loaded.accounts[till].balance == tillBefore + 500 &&
                loaded.accounts[loaded.residents[child].account].balance == 0 &&
                length(loaded.position(child) - before) > 2.f,
            "The real meal, payment, or paired journey did not finish after reload");
    conserved(loaded);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("A stocked clinic treats an escorted dependent and cancellation restores stock", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    Id clinic = localCareFacility(w, FacilityKind::Infirmary);
    Vec3 entrance = w.serviceApproach(clinic);
    place(w, child, w.accessible(entrance + Vec3{0, 0, 3}));
    place(w, 0, w.accessible(w.position(child) + Vec3{1.2f, 0, 0}));
    auto &r = w.residents[child];
    r.health = 60;
    Id wallet = w.residents[0].account;
    w.pay(w.dormAccount, wallet, w.householdReserve(0) + 1000, "test-care-budget");
    Money cash = w.accounts[wallet].balance;
    w.residents[0].automatic = true;
    require(w.dependentCareDecision(child), "Automatic guardian did not choose treatment");
    while (r.queuedAt == none && w.lives.at(child).careEscort != none)
      w.advance(5);
    require(r.queuedAt == clinic && w.facilities[clinic].stock == 9, "Clinic never admitted child");
    w.endDependentVisit(child);
    require(w.facilities[clinic].stock == 10 && r.queuedAt == none &&
                w.accounts[wallet].balance == cash && r.health < 65,
            "Cancelled treatment paid for or received an unused service");
    w.startDependentVisit(0, child);
    w.advance(1200);
    require(r.health >= 89 && w.facilities[clinic].stock == 9 &&
                w.accounts[wallet].balance == cash - 500,
            "A real staffed appointment did not transfer its fee and improve health");
    conserved(w);
  });
  test("A dependent gets a real bed lease and unpaid rent stays due if funding stops", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    Id bed = none;
    for (Id i = 0; std::size_t(i) < w.housing.size(); ++i)
      if (w.housing[i].active && w.housing[i].tenant == none) {
        bed = i;
        break;
      }
    require(bed != none, "Fixture lacks a vacant bed");
    Vec3 goal = w.homePosition(bed);
    place(w, child, w.accessible(goal + Vec3{0, 0, 2}));
    place(w, 0, w.accessible(goal + Vec3{1.2f, 0, 2}));
    w.residents[child].energy = .2f;
    auto &h = w.housing[bed];
    h.rent = 800;
    for (Id i = 0; std::size_t(i) < w.housing.size(); ++i)
      if (i != bed && w.housing[i].tenant == none)
        w.housing[i].rent = 10000000;
    Id wallet = w.residents[0].account;
    w.pay(w.dormAccount, wallet, w.householdReserve(0) + 4000, "test-housing-budget");
    Money cash = w.accounts[wallet].balance;
    w.setDependentFunding(0, child, true);
    w.startDependentVisit(0, child);
    require(w.lives.at(child).careBed && w.lives.at(child).careDestination == bed,
            "The paid bed route did not start");
    require(w.residentHomes[child] == none && h.tenant == none,
            "The guardian secured a lease before reaching the real bed");
    w.advance(240);
    require(h.tenant == child && w.residentHomes[child] == bed, "Paid bed was not assigned");
    require(w.near(child, goal, .8f) && w.residents[child].activity == Activity::Sleeping,
            "Dependent did not reach and use the bed");
    require(w.accounts[wallet].balance == cash - 800, "Initial rent was not charged exactly once");
    // Check the lease clocks separately from the child's survival needs over the next two days.
    while (!w.events.empty())
      w.events.pop();
    w.advance(86400);
    w.settleRent(child);
    require(h.arrears == 0 && w.accounts[wallet].balance == cash - 1600,
            "Renewal did not debit the guardian's own funds");
    w.setDependentFunding(0, child, false);
    w.advance(86400);
    w.settleRent(child);
    require(h.arrears == 800 && w.accounts[wallet].balance == cash - 1600,
            "Revoked funding erased arrears or continued charging the guardian");
    conserved(w);
  });
  test("Guardian-backed school charges only for an attended lesson and protects the reserve", [] {
    auto w = small();
    Id child = 2;
    auto &r = w.residents[child];
    r.age = 9;
    r.automatic = true;
    w.lives[child].born = w.time - r.age * year;
    w.lives[child].guardian = 0;
    auto wallet = w.residents[0].account;
    auto pupil = r.account;
    w.pay(pupil, w.dormAccount, w.accounts[pupil].balance, "test-empty-wallet");
    Id school = localCareFacility(w, FacilityKind::School);
    auto &f = w.facilities[school];
    Vec3 entrance = w.serviceApproach(school);
    place(w, child, w.accessible(entrance + Vec3{0, 0, 3}));
    w.setDependentFunding(0, child, true);
    Money reserve = w.householdReserve(0);
    auto balance = [&](Money amount) {
      Money delta = w.accounts[wallet].balance - amount;
      if (delta >= 0)
        w.pay(wallet, w.dormAccount, delta, "test-school-budget");
      else
        w.pay(w.dormAccount, wallet, -delta, "test-school-budget");
    };
    balance(reserve);
    require(!w.educationDecision(child), "School spent the guardian's protected reserve");
    balance(reserve + f.price);
    require(w.educationDecision(child), "Funded pupil did not plan a real lesson");
    w.advance(300);
    require(r.queuedAt == school && f.serving.front().sponsor == 0 &&
                w.accounts[wallet].balance == reserve + f.price,
            "School bypassed real admission or charged before completion");
    balance(reserve);
    w.advance(2000);
    require(w.education.at(child).lastDay == -1 && f.stock == 10 &&
                w.accounts[wallet].balance == reserve,
            "An interrupted lesson taught without payment or failed to release stock");
    place(w, child, entrance);
    balance(reserve + f.price);
    require(w.educationDecision(child), "Failed lesson could not be retried");
    w.advance(2400);
    require(w.education.at(child).lastDay == int(w.time / 86400) &&
                w.accounts[wallet].balance == reserve && w.accounts[pupil].balance == 0 &&
                f.stock == 9,
            "Completed staffed lesson did not pay from sponsor funds exactly once");
    conserved(w);
  });
  test("Missing actual care leaves a young child thirsty and harms their health", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    auto &r = w.residents[child];
    r.thirst = 1.1f;
    auto start = w.position(child);
    w.advance(7200);
    require(r.thirst > 1.2f && r.health < 99 && r.route.empty() &&
                length(w.position(child) - start) < .01f,
            "An unattended child got invisible water or independently travelled");
    conserved(w);
  });
  test("Partnership separation keeps private guardianship, while a household-only agreement can end",
       [] {
         auto w = small();
         pregnant(w);
         Id child = w.deliverBirth(0);
         w.setDependentFunding(0, child, true);
         w.endPartnership(1);
         require(w.guardianOf(child) == 0 && w.lives.at(child).careSponsor == 0 &&
                     w.lives.at(child).father == 1,
                 "Separation revoked guardianship or parentage");

         Id ward = 4;
         w.residents[ward].age = 5;
         w.residents[ward].automatic = true;
         w.lives.at(ward).born = w.time - 5 * year;
         w.relationships[4] = {0, 4, .8f, -3600, 0};
         place(w, ward, {100, 0, 101.5f});
         auto groupId = w.createHousehold(0);
         w.addHouseholdDependent(0, ward);
         require(w.guardianOf(ward) == 0 && w.householdOf(ward) == groupId,
                 "Household did not establish its agreed caregiver");
         w.leaveHousehold(0);
         require(w.guardianOf(ward) == none && w.lives.at(ward).formerGuardian == 0 &&
                     w.householdOf(ward) == none && w.guardianOf(child) == 0,
                 "Loss of the agreement leaked household permission or revoked private guardianship");
         rejects([&] { w.assumeGuardianship(0, ward); });
         rejects([&] { w.assumeGuardianship(2, ward); });
         w.assumeGuardianship(1, ward);
         require(w.guardianOf(ward) == 1 && w.lives.at(ward).mother == none,
                 "Trusted successor did not accept in person or acquired fictional parentage");
         conserved(w);
       });
  test("Temporary absence interrupts escorted treatment without opening up guardianship", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    Id clinic = localCareFacility(w, FacilityKind::Infirmary);
    place(w, child, w.accessible(w.serviceApproach(clinic) + Vec3{0, 0, 3}));
    place(w, 0, w.accessible(w.position(child) + Vec3{1.2f, 0, 0}));
    w.residents[child].health = 55;
    w.setDependentFunding(0, child, true);
    Id wallet = w.residents[0].account;
    Money cash = w.accounts[wallet].balance;
    w.startDependentVisit(0, child);
    for (int n = 0; n < 60 && w.residents[child].queuedAt == none; ++n)
      w.advance(5);
    require(w.residents[child].queuedAt == clinic && w.facilities[clinic].stock == 9,
            "Clinic did not admit the child before interruption");
    w.residents[0].activity = Activity::Restrained;
    w.decide(child, false);
    require(w.guardianOf(child) == 0 && w.lives.at(child).careEscort == none &&
                w.lives.at(child).formerGuardian == none && w.facilities[clinic].stock == 10 &&
                w.dependentCareStatus(child) == "family.guardian_unavailable" &&
                w.accounts[wallet].balance == cash,
            "Temporary absence did not release the visit or wrongly ended guardianship");
    rejects([&] { w.assumeGuardianship(1, child); });
    w.residents[0].activity = Activity::Idle;
    w.startDependentVisit(0, child);
    w.advance(1200);
    require(w.residents[child].health >= 84 && w.accounts[wallet].balance == cash - 500,
            "Returning guardian did not resume paid care with their existing authorization");
    conserved(w);
  });
  test("A guardian's death releases sponsored school; succession preserves kinship and requires consent",
       [] {
         auto w = small();
         pregnant(w);
         Id child = w.deliverBirth(0);
         auto &r = w.residents[child];
         r.age = 9;
         w.lives.at(child).born = w.time - 9 * year;
         auto name = r.name;
         Id school = localCareFacility(w, FacilityKind::School);
         place(w, child, w.serviceApproach(school));
         w.setDependentFunding(0, child, true);
         w.enrollLesson(child, school, 0);
         w.advance(120);
         require(r.queuedAt == school && w.facilities[school].stock == 9,
                 "The lesson had no live reservation to interrupt");
         w.kill(0);
         w.advance(1900);
         require(w.guardianOf(child) == none && w.lives.at(child).formerGuardian == 0 &&
                     w.lives.at(child).careSponsor == none && r.queuedAt == none &&
                     w.facilities[school].stock == 10 && w.education.at(child).lastDay == -1,
                 "Death let a funded obligation remain active or invented a lesson");
         auto path = slot("mega-guardian-vacancy.mdsave");
         w.save(path);
         auto loaded = World::load(path);
         require(loaded.guardianOf(child) == none && loaded.lives.at(child).formerGuardian == 0 &&
                     loaded.residents[child].name == name,
                 "Reload filled the vacancy or lost the permanent identity");
         // M03.3 saves could leave the dead adult in the active appointment.
         w.lives.at(child).formerGuardian = none;
         w.lives.at(child).guardian = 0;
         w.save(path);
         auto legacy = World::load(path);
         require(legacy.guardianOf(child) == none && legacy.lives.at(child).guardian == none &&
                     legacy.lives.at(child).formerGuardian == 0,
                 "Legacy reload retained a dead guardian as an active appointment");
         rejects([&] { loaded.assumeGuardianship(1, child); });
         place(loaded, 1, loaded.accessible(loaded.position(child) + Vec3{1.2f, 0, 0}));
         loaded.assumeGuardianship(1, child);
         require(loaded.guardianOf(child) == 1 && loaded.lives.at(child).mother == 0 &&
                     loaded.lives.at(child).father == 1 &&
                     loaded.accounts[loaded.residents[child].account].balance == 0 &&
                     loaded.dependentFunds(1, child) < 0,
                 "Succession changed parentage, transferred property, or copied funding consent");
         conserved(loaded);
         std::filesystem::remove(path);
         std::filesystem::remove(path.string() + ".meta.json");
       });
  test("After emigration an automatic parent walks to the child and accepts after reload", [] {
    auto w = small();
    pregnant(w);
    Id child = w.deliverBirth(0);
    place(w, 0, w.layout(0).entrance());
    w.depart(0);
    require(!w.residents[0].present && w.guardianOf(child) == none &&
                w.lives.at(child).formerGuardian == 0,
            "Emigration left an active guardian or invented a successor");
    Vec3 before = w.position(child);
    place(w, 1, w.accessible(before + Vec3{12, 0, 0}));
    w.residents[1].automatic = true;
    setAgeSleepSchedule(w.residents[1]);
    w.successionDecision(child);
    require(w.lives.at(child).successor == 1 && w.guardianOf(child) == none &&
                w.residents[1].task == TaskKind::GuardianSuccession,
            "The parent did not begin a physical visit or claimed care remotely");
    auto path = slot("mega-guardian-successor.mdsave");
    w.save(path);
    auto loaded = World::load(path);
    loaded.advance(240);
    require(loaded.guardianOf(child) == 1 && loaded.lives.at(child).successor == none &&
                loaded.lives.at(child).mother == 0 && loaded.lives.at(child).father == 1 &&
                loaded.near(1, before, 2.5f),
            "Saved prospective guardian did not continue their actual meeting");
    conserved(loaded);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("Retirement at seventy stops employment without deleting unpaid wages", [] {
    auto w = small();
    auto &r = w.residents[2];
    r.age = 69;
    r.automatic = true;
    w.lives[2].born = w.time - 70 * year;
    Id site = none;
    for (const auto &f : w.facilities)
      if (f.kind == FacilityKind::Office) {
        site = f.id;
        break;
      }
    require(site != none, "No office fixture");
    r.role = Role::Programmer;
    r.jobSite = site;
    r.employer = w.operatingAccount(site);
    r.routine.wageClaims[r.employer] = 123;
    w.facilities[site].employees.push_back(2);
    w.lifecycleTick();
    require(r.age == 70 && r.role == Role::Unemployed && r.jobSite == none && r.employer == none,
            "Age seventy did not retire employee");
    require(!r.routine.wageClaims.empty(), "Retirement erased already earned wages");
    require(std::find(w.facilities[site].employees.begin(), w.facilities[site].employees.end(),
                      2) == w.facilities[site].employees.end(),
            "Retired worker still staffs facility");
    conserved(w);
  });
  test("Retirement waits for actual cargo and medical commitments before clearing a job", [] {
    auto w = small();
    auto &r = w.residents[2];
    r.age = 70;
    r.automatic = true;
    w.lives[2].born = w.time - 70 * year;
    Id site = none;
    for (const auto &f : w.facilities)
      if (f.kind == FacilityKind::Shop) {
        site = f.id;
        break;
      }
    require(site != none, "No retail fixture");
    r.role = Role::Courier;
    r.jobSite = site;
    r.employer = w.operatingAccount(site);
    auto item = add(w, 2, ItemKind::Food);
    r.carrying = item;
    w.lifecycleTick();
    require(r.role == Role::Courier && r.carrying == item && r.jobSite == site,
            "Retirement abandoned actual carried cargo");
    r.carrying = none;
    r.role = Role::Medic;
    require(!w.ambulances.empty(), "No ambulance fixture");
    r.medicalDuty = 0;
    w.lifecycleTick();
    require(r.role == Role::Medic && r.medicalDuty == 0 && r.jobSite == site,
            "Retirement abandoned medical duty");
    r.medicalDuty = none;
    w.lifecycleTick();
    require(r.role == Role::Unemployed && r.jobSite == none,
            "Completed commitments prevented ordinary retirement");
    conserved(w);
  });
  test("Automatic elders are not rehired while a manual elder retains a chosen job", [] {
    auto w = small();
    Id site = none;
    for (auto &f : w.facilities) {
      f.hiring = false;
      if (f.kind == FacilityKind::Shop && site == none)
        site = f.id;
    }
    require(site != none, "No shop fixture");
    auto &f = w.facilities[site];
    f.manager = 0;
    f.hiring = true;
    f.open = true;
    f.wageOffer = 1000;
    f.staffRole = Role::Vendor;
    f.staffNeeded = 1;
    auto &r = w.residents[2];
    r.age = 70;
    r.automatic = true;
    w.lives[2].born = w.time - 70 * year;
    w.residentPlans[2].nextCareer = w.time;
    w.careerDecision(2);
    require(r.task != TaskKind::EconomicVisit && r.role == Role::Unemployed,
            "Retired autonomous elder sought an ordinary job");
    rejects([&] { w.hireEmployee(0, site, 2, Role::Vendor, 8); });
    r.automatic = false;
    w.chooseJob(2, Role::Vendor, site);
    require(r.role == Role::Vendor && r.jobSite == site, "Manual elder could not choose work");
    w.lifecycleTick();
    require(r.role == Role::Vendor && r.jobSite == site,
            "Automatic retirement overrode a manual elder's explicit work choice");
    conserved(w);
  });
  test("Old age applies causal health pressure instead of leaving static immortal adults", [] {
    auto w = small();
    auto &r = w.residents[2];
    r.age = 95;
    w.lives[2].born = w.time - 95 * year;
    r.health = 50;
    r.hunger = r.thirst = .9f;
    w.time += 3600;
    w.needs(2);
    require(r.health < 50, "Old-age pressure is missing from real needs updates");
    conserved(w);
  });
  test("Invalid family clocks, dangling references and cyclic ancestry are rejected", [] {
    auto w = small();
    w.lives[0].mother = 1000000;
    rejects([&] { w.validateLifecycle(); });
    w.lives[0].mother = 0;
    rejects([&] { w.validateLifecycle(); });
    w.lives[0].mother = 1;
    w.lives[1].mother = 0;
    rejects([&] { w.validateLifecycle(); });
    w.lives[0].mother = w.lives[1].mother = none;
    w.lives[0].born = w.time + 1;
    rejects([&] { w.validateLifecycle(); });
  });
  test("One-sided partners and inconsistent pending pregnancies are rejected", [] {
    auto w = small();
    w.lives[0].partner = 1;
    rejects([&] { w.validateLifecycle(); });
    w.lives[1].partner = 0;
    w.lives[0].pregnancyFather = 1;
    w.lives[0].pregnantUntil = -1;
    rejects([&] { w.validateLifecycle(); });
  });
  test("Nonurgent self-care does not consume medicine already promised to a household member", [] {
    auto w = small();
    group(w);
    auto medicine = add(w, 0, ItemKind::Medicine);
    w.residents[1].health = 50;
    auto request = w.requestHouseholdSupply(1, ItemKind::Medicine);
    w.volunteerHouseholdSupply(0, request);
    require(w.householdSupplies[request].item == medicine, "Fixture did not claim medicine");
    place(w, 1, {110, 0, 100});
    w.residents[0].health = 80;
    w.residents[0].automatic = true;
    w.residentPlans[0].nextDaily = w.time + 3600;
    w.decide(0, false);
    require(!w.items[medicine].consumed && w.householdSupplyReserved(medicine),
            "Nonurgent fallback stole a promised medicine");
    require(!w.residents[0].route.empty() && w.residents[0].task == TaskKind::HouseholdMeet,
            "Helper did not physically continue the reserved medicine handover");
    conserved(w);
  });
  test("Nonurgent hunger does not consume food already promised to a household member", [] {
    auto w = small();
    group(w);
    auto first = add(w, 0, ItemKind::Food);
    auto second = add(w, 0, ItemKind::Food);
    w.residents[1].hunger = .8f;
    auto request = w.requestHouseholdSupply(1, ItemKind::Food);
    w.volunteerHouseholdSupply(0, request);
    auto promised = w.householdSupplies[request].item;
    require(promised == first || promised == second, "Fixture did not claim food");
    place(w, 1, {110, 0, 100});
    w.residents[0].hunger = .6f;
    w.residents[0].automatic = true;
    w.residentPlans[0].nextDaily = w.time + 3600;
    w.decide(0, false);
    require(!w.items[promised].consumed && w.householdSupplyReserved(promised),
            "Nonurgent fallback consumed a promised meal");
    require(!w.residents[0].route.empty() && w.residents[0].task == TaskKind::HouseholdMeet,
            "Helper did not physically continue the reserved meal handover");
    conserved(w);
  });
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
