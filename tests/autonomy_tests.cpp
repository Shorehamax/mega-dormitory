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
  for (const auto &road : w.roads)
    w.activateRoad(road.id, false);
  while (!w.events.empty())
    w.events.pop();
  w.time = 10 * 3600;
  for (auto &r : w.residents) {
    w.clockOut(r.id);
    w.leaveQueue(r.id);
    r.automatic = false;
    r.age = 30;
    w.lives[r.id].born = w.time - r.age * 31536000.;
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
static Id add(World &w, Id id, ItemKind kind) {
  Item i;
  i.id = Id(w.items.size());
  i.owner = w.residents[id].account;
  i.carrier = id;
  i.kind = kind;
  i.pos = w.position(id);
  w.items.push_back(i);
  w.residents[id].items.push_back(i.id);
  return i.id;
}
static Id shop(World &w) {
  for (auto &f : w.facilities)
    if (f.kind == FacilityKind::Shop && f.floor == 0)
      return f.id;
  throw std::runtime_error("No shop");
}
static void arm(World &w, Id id = 0) {
  auto &r = w.residents[id];
  r.automatic = true;
  auto &p = w.residentPlans[id];
  p.nextShopping = w.time;
  p.nextCareer = p.nextBusiness = p.nextListing = w.time + 86400 * 3;
  p.day = int(w.time / 86400);
}
static void finishWalk(World &w, Id id) {
  require(!w.residents[id].route.empty(), "Expected a physical journey");
  w.advance(w.residents[id].route.back().time - w.time + .01, 100000);
}
static void courier(World &w, Id shop, Id id = 2) {
  auto &r = w.residents[id];
  r.automatic = true;
  r.role = Role::Courier;
  r.jobSite = shop;
  r.employer = w.operatingAccount(shop);
  r.routine.shiftStart = 0;
  r.routine.shiftHours = 24;
  r.routine.daysOff = 0;
  w.facilities[shop].employees.push_back(id);
  place(w, id, w.facilities[shop].pos + Vec3{0, 0, 1.6f});
}
static void conserved(const World &w) {
  require(std::accumulate(w.accounts.begin(), w.accounts.end(), Money(0),
                          [](Money a, const Account &b) { return a + b.balance; }) == 0,
          "Money created internally");
  w.validate();
}
static void disableDevices(World &w, Id id) {
  for (Id item : w.residents[id].items)
    if (w.items[item].kind == ItemKind::Phone || w.items[item].kind == ItemKind::Laptop)
      w.items[item].durability = 0;
}
int main() {
  test("Household reserve protects rent, arrears and necessities", [] {
    auto w = small();
    arm(w);
    auto account = w.residents[0].account;
    auto reserve = w.householdReserve(0);
    w.pay(account, 0, w.accounts[account].balance, "test-outflow");
    w.pay(0, account, reserve + 500, "test-inflow");
    w.householdShopping(0);
    require(w.orders.empty() && w.residentPlans[0].action == AutonomyAction::Essentials,
            "Spent protected budget");
    conserved(w);
  });
  test("A resident orders real stock into escrow and refuses a duplicate pending order", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    arm(w);
    auto cash = w.accounts[w.residents[0].account].balance;
    int stock = w.facilities[f].stock;
    w.householdShopping(0);
    require(w.orders.size() == 1 && w.orders[0].product == ItemKind::Food &&
                w.orders[0].state == OrderState::ToPickup,
            "No real household order");
    auto &o = w.orders[0];
    require(w.accounts[o.escrow].balance == o.price + o.deliveryFee &&
                w.accounts[w.residents[0].account].balance == cash - o.price - o.deliveryFee &&
                w.facilities[f].stock == stock - 1,
            "Order invented goods or payment");
    w.residentPlans[0].nextShopping = w.time;
    w.householdShopping(0);
    require(w.orders.size() == 1, "Duplicate pending order");
    conserved(w);
  });
  test("An autonomous courier physically completes the household purchase", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    place(w, 0, w.facilities[f].pos + Vec3{8, 0, 6});
    arm(w);
    w.householdShopping(0);
    require(w.orders.size() == 1, "Purchase not placed");
    w.decide(2);
    for (int n = 0; n < 120 && w.orders[0].state != OrderState::Delivered; ++n)
      w.advance(60, 100000);
    require(w.orders[0].state == OrderState::Delivered && w.items[w.orders[0].item].carrier == 0 &&
                w.accounts[w.orders[0].escrow].balance == 0,
            "Delivery was not a physical handover");
    conserved(w);
  });
  test("Shops without working couriers or stock do not receive automatic orders", [] {
    auto w = small();
    Id f = shop(w);
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    arm(w);
    w.householdShopping(0);
    require(w.orders.empty(), "Ordered without delivery capacity");
    courier(w, f);
    w.facilities[f].stock = 0;
    w.residentPlans[0].nextShopping = w.time;
    w.householdShopping(0);
    require(w.orders.empty(), "Ordered nonexistent stock");
    conserved(w);
  });
  test("Second-hand trade requires an actual meeting and preserves ownership until then", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {65, 0, 60});
    Id item = add(w, 1, ItemKind::Food);
    w.listItem(1, item, 400);
    arm(w);
    auto buyer = w.accounts[w.residents[0].account].balance,
         seller = w.accounts[w.residents[1].account].balance;
    w.householdShopping(0);
    require(w.residents[0].task == TaskKind::TradeMeet &&
                w.items[item].owner == w.residents[1].account &&
                w.accounts[w.residents[0].account].balance == buyer,
            "Trade teleported or charged early");
    w.advance(w.residents[0].route.back().time - w.time + .01, 100000);
    require(w.items[item].owner == w.residents[0].account && w.items[item].carrier == 0 &&
                w.accounts[w.residents[0].account].balance == buyer - 400 &&
                w.accounts[w.residents[1].account].balance == seller + 400,
            "Physical resale failed");
    conserved(w);
  });
  test("A seller changing the agreed price cancels the journey without payment", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {65, 0, 60});
    Id item = add(w, 1, ItemKind::Food);
    w.listItem(1, item, 400);
    arm(w);
    w.householdShopping(0);
    auto cash = w.accounts[w.residents[0].account].balance;
    w.listItem(1, item, 650);
    w.advance(w.residents[0].route.back().time - w.time + .01, 100000);
    require(w.items[item].carrier == 1 && w.accounts[w.residents[0].account].balance == cash &&
                w.residentPlans[0].tradeItem == none,
            "Price hike bypassed agreement");
    conserved(w);
  });
  test("A secondhand purchase honors the personal commitments made while walking", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {65, 0, 60});
    Id item = add(w, 1, ItemKind::Food);
    w.listItem(1, item, 400);
    arm(w);
    w.householdShopping(0);
    w.residentPlans[0].spentToday = 19900;
    auto before = w.accounts[w.residents[0].account].balance;
    finishWalk(w, 0);
    require(w.items[item].carrier == 1 && w.accounts[w.residents[0].account].balance == before,
            "A stale quote exceeded the daily purchase commitment");
    conserved(w);
  });
  test("Repeated automatic resale lists spares without listing the last useful copy", [] {
    auto w = small();
    disableDevices(w, 0);
    Id first = add(w, 0, ItemKind::Phone), second = add(w, 0, ItemKind::Phone);
    arm(w);
    auto &plan = w.residentPlans[0];
    plan.nextShopping = plan.nextStorage = plan.nextHousehold = w.time + 86400;
    plan.nextListing = w.time;
    w.autonomyDecision(0);
    require(w.items[first].askingPrice > 0 && w.items[second].askingPrice == 0,
            "First sale did not retain a real working copy");
    plan.nextListing = w.time;
    w.autonomyDecision(0);
    require(w.items[second].askingPrice == 0, "An open ad counted as the retained copy");
    place(w, 1, w.position(0) + Vec3{1, 0, 0});
    w.buyItem(1, first);
    require(w.items[first].carrier == 1 && w.items[second].carrier == 0 &&
                plan.action == AutonomyAction::Sold,
            "Physical sale did not transfer only the surplus");
    conserved(w);
  });
  test("Plans and pending physical trades survive native save/reload", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {65, 0, 60});
    Id item = add(w, 1, ItemKind::Food);
    w.listItem(1, item, 400);
    arm(w);
    w.householdShopping(0);
    auto path = std::filesystem::temp_directory_path() / "mega-autonomy-trade.mdsave";
    w.save(path);
    auto v = World::load(path);
    require(v.residentPlans.at(0).tradeItem == item && v.residents[0].task == TaskKind::TradeMeet,
            "Plan was not restored");
    v.advance(v.residents[0].route.back().time - v.time + .01, 100000);
    require(v.items[item].carrier == 0, "Restored trade did not finish");
    conserved(v);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("A resident without a device walks to a paid public computer to order a phone", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    disableDevices(w, 0);
    w.pay(0, w.residents[0].account, 20000, "test-device-savings");
    place(w, 0, w.facilities[f].pos + Vec3{5, 0, 5});
    w.residents[0].hunger = .1f;
    arm(w);
    w.householdShopping(0);
    require(w.residents[0].task == TaskKind::ShoppingTerminal,
            "Device appeared without physical computer access");
    Id terminal = w.residents[0].target;
    auto income = w.accounts[w.operatingAccount(terminal)].balance;
    for (int n = 0; n < 120 && w.orders.empty(); ++n)
      w.advance(30, 100000);
    require(w.orders.size() == 1 && w.orders[0].product == ItemKind::Phone &&
                w.accounts[w.operatingAccount(terminal)].balance >=
                    income + w.facilities[terminal].price * 5,
            "Paid terminal did not enable the phone order");
    conserved(w);
  });
  test("Public computer capacity is enforced before charging", [] {
    auto w = small();
    Id f = w.nearestAt({0, 0, 0}, FacilityKind::Terminal);
    w.facilities[f].stations = 1;
    place(w, 0, w.facilities[f].pos + Vec3{0, 0, 1.6f});
    place(w, 1, w.facilities[f].pos + Vec3{.8f, 0, 1.6f});
    w.useTerminal(1, f, 5);
    auto cash = w.accounts[w.residents[0].account].balance;
    rejects([&] { w.useTerminal(0, f, 5); });
    require(w.accounts[w.residents[0].account].balance == cash,
            "Occupied terminal charged customer");
    conserved(w);
  });
  test("Computer fees are part of the budget and are rechecked at arrival", [] {
    auto w = small();
    Id shopId = shop(w);
    courier(w, shopId);
    disableDevices(w, 0);
    w.pay(0, w.residents[0].account, 30000, "test-device-savings");
    place(w, 0, w.facilities[shopId].pos + Vec3{5, 0, 5});
    w.residents[0].hunger = .1f;
    arm(w);
    w.householdShopping(0);
    require(w.residents[0].task == TaskKind::ShoppingTerminal, "No budgeted terminal visit");
    w.facilities[w.residents[0].target].price = 2000;
    Money before = w.accounts[w.residents[0].account].balance;
    finishWalk(w, 0);
    require(w.orders.empty() && w.residents[0].terminal == none &&
                w.accounts[w.residents[0].account].balance == before,
            "Terminal charged before checking the combined budget");
    conserved(w);
  });
  test("Job seekers choose an actual funded vacancy and receive its shift and wage", [] {
    auto w = small();
    Id f = shop(w);
    for (auto &site : w.facilities)
      site.hiring = false;
    w.facilities[f].hiring = true;
    w.facilities[f].staffNeeded = 1;
    w.facilities[f].staffRole = Role::Vendor;
    w.facilities[f].wageOffer = 2000;
    place(w, 0, w.facilities[f].pos + Vec3{5, 0, 5});
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    require(w.residents[0].task == TaskKind::EconomicVisit && w.residents[0].jobSite == none,
            "Accepted the vacancy remotely");
    finishWalk(w, 0);
    require(w.residents[0].jobSite == f && w.residents[0].role == Role::Vendor &&
                w.residents[0].hourlyWage == 2000 &&
                w.residents[0].employer == w.operatingAccount(f),
            "Career was decorative");
    auto old = w.residentPlans[0].lastCareer;
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    require(w.residentPlans[0].lastCareer == old, "Resident repeatedly changed career");
    conserved(w);
  });
  test("Unfunded employers cannot recruit through autonomy", [] {
    auto w = small();
    for (auto &f : w.facilities) {
      auto account = w.operatingAccount(f.id);
      w.pay(account, 0, w.accounts[account].balance, "test-outflow");
    }
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    require(w.residents[0].role == Role::Unemployed, "Unfunded job was accepted");
    conserved(w);
  });
  test("The first applicant to arrive takes the last real office desk", [] {
    auto w = small();
    Id office = w.nearestAt({0, 0, 0}, FacilityKind::Office);
    for (auto &site : w.facilities)
      site.hiring = site.id == office;
    auto &f = w.facilities[office];
    f.stations = 1;
    f.opensAt = 9;
    f.openHours = 8;
    w.pay(0, w.operatingAccount(office), 500000, "test-payroll");
    for (Id id : {0, 1}) {
      place(w, id, f.pos + Vec3{4.f + 4.f * id, 0, 5});
      arm(w, id);
      w.residentPlans[id].nextCareer = w.time;
      w.careerDecision(id);
      require(w.residents[id].task == TaskKind::EconomicVisit, "Applicant could not start travel");
    }
    finishWalk(w, 0);
    finishWalk(w, 1);
    require(w.residents[0].jobSite == office && w.residents[1].jobSite == none &&
                w.residentPlans[1].action == AutonomyAction::VisitChanged,
            "An occupied desk accepted another worker on the same shift");
    conserved(w);
  });
  test("Urgent needs interrupt a market visit without accepting the vacancy", [] {
    auto w = small();
    Id f = shop(w);
    for (auto &site : w.facilities)
      site.hiring = site.id == f;
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    require(w.residents[0].task == TaskKind::EconomicVisit, "Expected a job visit");
    w.residents[0].thirst = 1.15f;
    w.decide(0);
    require(w.residents[0].jobSite == none && w.residents[0].task == TaskKind::Service &&
                w.facilities[w.residents[0].target].kind == FacilityKind::Water &&
                w.residentPlans[0].economicVisit.facility == none,
            "An optional job visit blocked essential care");
    conserved(w);
  });
  test("A wealthy resident buys an operating business and earns only real subsequent fees", [] {
    auto w = small();
    Id f = w.nearestAt({0, 0, 0}, FacilityKind::Water);
    w.facilities[f].askingPrice = 100000;
    w.facilities[f].price = 1000;
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    place(w, 3, w.facilities[f].pos + Vec3{0, 0, 2.4f});
    w.joinQueue(3, f);
    w.pay(0, w.residents[0].account, 2000000, "test-capital");
    arm(w);
    w.residentPlans[0].nextBusiness = w.time;
    auto original = w.facilities[f].owner;
    auto seller = w.accounts[original].balance;
    auto cash = w.accounts[w.residents[0].account].balance;
    w.businessDecision(0);
    require(w.residents[0].task == TaskKind::EconomicVisit && w.facilities[f].owner == original &&
                w.accounts[w.residents[0].account].balance == cash,
            "Bought a business without visiting");
    finishWalk(w, 0);
    require(w.facilities[f].owner == w.residents[0].account &&
                w.accounts[original].balance == seller + 101000 &&
                w.accounts[w.residents[0].account].balance == cash - 100000,
             "Investment invented ownership or profit");
    place(w, 4, w.facilities[f].pos + Vec3{0, 0, 2.4f});
    w.joinQueue(4, f);
    double until = w.facilities[f].serving[0].until;
    w.advance(until - w.time + .01, 100000);
    require(w.accounts[w.residents[0].account].balance == cash - 100000 + 1000,
            "Business did not earn the real customer's payment");
    conserved(w);
  });
  test("Business savings and the uncharged visit survive reload; stale sales do not close", [] {
    auto w = small();
    Id f = w.nearestAt({0, 0, 0}, FacilityKind::Water);
    for (auto &site : w.facilities)
      site.askingPrice = site.id == f ? 100000 : 0;
    w.facilities[f].price = 1000;
    w.facilities[f].duration = 1800;
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    place(w, 3, w.facilities[f].pos + Vec3{0, 0, 2.4f});
    w.joinQueue(3, f);
    Id owner = w.facilities[f].owner, buyer = w.residents[0].account;
    w.pay(buyer, 0, w.accounts[buyer].balance, "test-reset-savings");
    w.pay(0, buyer, w.householdReserve(0) + 129999, "test-savings");
    arm(w);
    auto &plan = w.residentPlans[0];
    plan.nextBusiness = w.time;
    w.businessDecision(0);
    require(plan.savingsTarget == f && plan.savingsGoal == 130000 && w.residents[0].route.empty(),
            "Savings goal excluded operating money or committed funds early");
    auto path = std::filesystem::temp_directory_path() / "mega-autonomy-business.mdsave";
    w.save(path);
    w = World::load(path);
    require(w.residentPlans[0].savingsTarget == f && w.residentPlans[0].savingsGoal == 130000,
            "Savings goal was not restored");
    w.pay(0, buyer, 1, "test-savings-top-up");
    w.residentPlans[0].nextBusiness = w.time;
    w.businessDecision(0);
    w.save(path);
    w = World::load(path);
    require(w.residents[0].task == TaskKind::EconomicVisit &&
                w.residentPlans[0].economicVisit.price == 100000,
            "Walking visit or quoted amount was not restored");
    w.facilities[f].askingPrice = 100001;
    auto cash = w.accounts[buyer].balance;
    finishWalk(w, 0);
    require(w.accounts[buyer].balance == cash && w.facilities[f].owner == owner &&
                w.residentPlans[0].action == AutonomyAction::VisitChanged,
            "A stale quote spent the customer's savings");
    conserved(w);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".bak");
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("Trusted neighbors hand over a spare meal while retaining their own reserve", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[0].aggression = .1f;
    w.residents[1].hunger = .8f;
    Id a = add(w, 0, ItemKind::Food), b = add(w, 0, ItemKind::Food);
    w.relationships[1] = {0, 1, .6f, -3600, 0};
    require(w.shareFood(0, 1), "Friend would not share surplus food");
    require(w.items[b].owner == w.residents[1].account && w.items[b].carrier == 1 &&
                w.items[a].carrier == 0,
            "Meal was conjured or giver lost last meal");
    require(!w.shareFood(0, 1), "Aid cooldown or reserve bypassed");
    auto trust = w.trust(0, 1);
    w.consumeItem(1, b);
    require(w.residents[1].hunger < .3f && w.trust(0, 1) == trust,
            "Gift did not become usable food");
    conserved(w);
  });
  test("Unwilling or distant requests cannot take another resident's food", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[1].hunger = .8f;
    add(w, 0, ItemKind::Food);
    add(w, 0, ItemKind::Food);
    w.residents[0].personality.generosity = .2f;
    require(!w.shareFood(0, 1), "Stranger took food without consent");
    w.relationships[1] = {0, 1, .6f, -3600, 0};
    place(w, 1, {80, 0, 60});
    require(!w.shareFood(0, 1), "Food teleported between friends");
    conserved(w);
  });
  test("Dead pickup couriers release the parcel for another real worker", [] {
    auto w = small();
    Id f = shop(w);
    Id o = w.order(0, f, ItemKind::Food);
    courier(w, f);
    if (w.orders[o].state == OrderState::Waiting)
      w.assignDelivery(o, 2);
    w.kill(2);
    w.orderTick();
    require(w.orders[o].state == OrderState::Waiting && w.orders[o].courier == none,
            "Dead courier kept reservation");
    courier(w, f, 4);
    w.assignDelivery(o, 4);
    require(w.orders[o].courier == 4, "Parcel could not be reassigned");
    conserved(w);
  });
  test("Lost shipped parcels settle goods and refund only unearned delivery once", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    Id o = w.order(0, f, ItemKind::Food);
    if (w.orders[o].state == OrderState::Waiting)
      w.assignDelivery(o, 2);
    place(w, 2, w.facilities[f].pos + Vec3{0, 0, 1.6f});
    w.pickup(o, 2);
    auto cash = w.accounts[w.residents[0].account].balance,
         shopCash = w.accounts[w.operatingAccount(f)].balance;
    w.kill(2);
    w.orderTick();
    require(w.orders[o].state == OrderState::Lost && w.accounts[w.orders[o].escrow].balance == 0 &&
                w.accounts[w.residents[0].account].balance == cash + w.orders[o].deliveryFee &&
                w.accounts[w.operatingAccount(f)].balance == shopCash + w.orders[o].price,
            "Lost parcel stranded escrow or refunded shipped goods twice");
    auto after = w.accounts[w.residents[0].account].balance;
    w.orderTick();
    require(w.accounts[w.residents[0].account].balance == after, "Refund repeated");
    conserved(w);
  });
  test("Manual, child, airborne and urgent residents are not commandeered by planning", [] {
    auto w = small();
    w.autonomyDecision(0);
    require(w.residentPlans.empty(), "Manual player was commandeered");
    arm(w);
    w.residents[0].age = 12;
    w.lives[0].born = w.time - w.residents[0].age * 31536000.;
    require(!w.autonomyDecision(0) && w.orders.empty(), "Child made adult financial decisions");
    w.residents[0].age = 25;
    w.lives[0].born = w.time - w.residents[0].age * 31536000.;
    place(w, 0, {0, 10, 0});
    w.stepBody(0, {}, .02f);
    require(!w.autonomyDecision(0) && w.orders.empty(), "Planning interrupted falling");
    conserved(w);
  });
  test("Malformed resident-plan references and enum values are rejected", [] {
    auto w = small();
    arm(w);
    w.residentPlans[0].order = 999999;
    rejects([&] { w.validate(); });
    w.residentPlans[0].order = none;
    w.residentPlans[0].action = AutonomyAction(999);
    rejects([&] { w.validate(); });
  });
  test("Residents wait briefly for nearby delivery but urgent thirst still takes priority", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    arm(w);
    w.householdShopping(0);
    require(w.autonomyDecision(0) && w.residentPlans[0].action == AutonomyAction::WaitingDelivery,
            "Buyer wandered away from an imminent handover");
    w.residents[0].thirst = 1.1f;
    w.decide(0);
    require(w.residents[0].task == TaskKind::Service &&
                w.facilities[w.residents[0].target].kind == FacilityKind::Water,
            "Waiting for a parcel overrode urgent survival");
    conserved(w);
  });
  test("A worker can leave an unpaid employer without forgiving the debt", [] {
    auto w = small();
    Id source = shop(w);
    Id target = w.nearestAt({0, 0, 0}, FacilityKind::Water);
    for (auto &f : w.facilities)
      f.hiring = false;
    w.facilities[source].hiring = true;
    w.facilities[source].staffRole = Role::Vendor;
    w.facilities[source].staffNeeded = 1;
    w.chooseJob(0, Role::Vendor, source);
    w.residents[0].hourlyWage = 1500;
    w.residents[0].routine.shiftStart = 14;
    Id debtor = w.residents[0].employer;
    w.pay(debtor, 0, w.accounts[debtor].balance, "test-employer-insolvency");
    w.residents[0].routine.wageClaims[debtor] = 30000;
    auto &offer = w.facilities[target];
    offer.kind = FacilityKind::Shop;
    offer.staffRole = Role::Vendor;
    offer.staffNeeded = 1;
    offer.wageOffer = 1000;
    offer.hiring = true;
    place(w, 0, offer.pos + Vec3{4, 0, 5});
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    finishWalk(w, 0);
    require(w.residents[0].jobSite == target && w.residents[0].routine.wageClaims[debtor] == 30000,
            "Changing jobs erased unpaid wages or trapped the worker");
    conserved(w);
  });
  test("Career choices fill a real night vacancy and adjust the sleep schedule", [] {
    auto w = small();
    Id f = shop(w);
    for (auto &site : w.facilities)
      site.hiring = false;
    auto &site = w.facilities[f];
    site.hiring = true;
    site.staffNeeded = 1;
    site.staffRole = Role::Vendor;
    site.wageOffer = 2500;
    for (Id id : {1, 2}) {
      auto &worker = w.residents[id];
      worker.role = Role::Vendor;
      worker.jobSite = f;
      worker.employer = w.operatingAccount(f);
      worker.routine.shiftStart = id == 1 ? 6 : 14;
      site.employees.push_back(id);
    }
    place(w, 0, site.pos + Vec3{4, 0, 5});
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    finishWalk(w, 0);
    require(w.residents[0].role == Role::Vendor && w.residents[0].routine.shiftStart == 22 &&
                w.residents[0].routine.sleepStart == 8,
            "Night worker kept a daytime schedule");
    conserved(w);
  });
  test("Unattended fire stations can still recruit real professional firefighters", [] {
    auto w = small();
    Id f = w.nearestAt({0, 0, 0}, FacilityKind::FireStation);
    for (auto &site : w.facilities)
      site.hiring = false;
    w.facilities[f].hiring = true;
    w.facilities[f].staffNeeded = 0;
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    arm(w);
    w.residentPlans[0].nextCareer = w.time;
    w.careerDecision(0);
    finishWalk(w, 0);
    require(w.residents[0].role == Role::Firefighter && w.residents[0].jobSite == f,
            "Self-service equipment flag prevented firefighter employment");
    conserved(w);
  });
  test("A parcel remains with its courier while the recipient is airborne", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    Id order = w.order(0, f, ItemKind::Food);
    place(w, 0, {0, 4, 0});
    w.stepBody(0, {}, .02f);
    place(w, 2, w.facilities[f].pos + Vec3{1.6f, 0, 0});
    w.pickup(order, 2);
    require(w.orders[order].state == OrderState::ToCustomer && w.residents[2].route.empty() &&
                w.items[w.orders[order].item].carrier == 2,
            "Courier routed into empty air");
    w.advance(96, 100000);
    place(w, 0, w.facilities[f].pos + Vec3{5, 0, 5});
    w.decide(2);
    for (int n = 0; n < 120 && w.orders[order].state != OrderState::Delivered; ++n)
      w.advance(60, 100000);
    require(w.orders[order].state == OrderState::Delivered, "Paused delivery never resumed");
    conserved(w);
  });
  test("An interrupted courier cannot be reserved for two parcels", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    Id first = w.order(0, f, ItemKind::Food);
    place(w, 2, w.facilities[f].pos + Vec3{2, 0, 2});
    Id second = w.order(0, f, ItemKind::Food);
    require(w.orders[first].courier == 2 && w.orders[second].state == OrderState::Waiting,
            "Courier was automatically double-booked");
    rejects([&] { w.assignDelivery(second, 2); });
    conserved(w);
  });
  test("An interrupted uncollected parcel changes courier without payment or stock duplication", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    courier(w, f, 4);
    arm(w);
    Id order = w.order(0, f, ItemKind::Food);
    Id prior = w.orders[order].courier;
    require(prior != none, "Expected a pickup assignment");
    w.residents[prior].health = 49;
    Money escrow = w.accounts[w.orders[order].escrow].balance;
    int stock = w.facilities[f].stock;
    auto news = w.newsSequence;
    w.orderTick();
    require(w.orders[order].state == OrderState::Waiting && w.orders[order].courier == none &&
                w.residents[prior].task == TaskKind::None &&
                w.residentPlans.at(0).lastChange == PlanChange::CourierChanged &&
                w.newsSequence == news,
            "Ill courier pinned a parcel or generated a failed-action entry");
    w.dispatchOrder(order);
    require(w.orders[order].courier != none && w.orders[order].courier != prior &&
                w.accounts[w.orders[order].escrow].balance == escrow &&
                w.facilities[f].stock == stock,
            "Reassignment changed the original stock or escrow");
    conserved(w);
  });
  test("Losing a job abandons the old commute and permits a new interview", [] {
    auto w = small();
    Id office = w.nearestAt({0, 0, 0}, FacilityKind::Office);
    Id company = w.companyForAccount(w.operatingAccount(office));
    require(company != none, "Expected a company workplace");
    Id target = shop(w);
    for (auto &f : w.facilities)
      f.hiring = f.id == office || f.id == target;
    w.chooseJob(0, Role::Programmer, office);
    arm(w);
    w.residentPlans[0].lastCareer = w.time;
    w.residentPlans[0].nextCareer = w.time + 86400;
    place(w, 0, w.facilities[target].pos + Vec3{5, 0, 5});
    w.travel(0, w.facilities[office].pos, TaskKind::Work, office);
    Vec3 before = w.position(0);
    w.dismissEmployee(w.companies[company].owner, office, 0);
    require(w.residents[0].task == TaskKind::None && w.residents[0].jobSite == none &&
                length(w.position(0) - before) < .001f &&
                w.residentPlans[0].lastChange == PlanChange::JobLost,
            "Job loss did not clear the old trip in place");
    w.facilities[office].hiring = false;
    w.careerDecision(0);
    require(w.residents[0].task == TaskKind::EconomicVisit && w.residents[0].target == target,
            "Job loss left a recently hired worker locked out of vacancies");
    conserved(w);
  });
  test("Changing occupation releases an uncollected parcel without losing the buyer's money", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    Id order = w.order(0, f, ItemKind::Food);
    auto balance = w.accounts[w.orders[order].escrow].balance;
    w.facilities[f].staffRole = Role::Vendor;
    w.facilities[f].staffNeeded = 1;
    w.chooseJob(2, Role::Vendor, f);
    w.orderTick();
    require(w.orders[order].state == OrderState::Waiting && w.orders[order].courier == none &&
                w.residents[2].route.empty() &&
                w.accounts[w.orders[order].escrow].balance == balance,
            "Career change kept a phantom parcel reservation");
    conserved(w);
  });
  test("A builder honors an assigned physical contract before changing career", [] {
    auto w = small();
    w.pay(0, w.residents[0].account, 1000000, "test-construction-capital");
    Id project = w.commissionFacility(0, FacilityKind::Toilet, 1, {80, 3, 80}, 1);
    Id workshop = w.nearest(2, FacilityKind::Workshop);
    w.chooseJob(2, Role::Builder, workshop);
    w.residents[2].routine.shiftStart = 0;
    w.residents[2].routine.shiftHours = 24;
    w.residents[2].routine.daysOff = 0;
    w.assignBuilder(project, 2);
    Id offer = shop(w);
    w.facilities[offer].wageOffer = 5000;
    w.facilities[offer].staffRole = Role::Vendor;
    w.facilities[offer].staffNeeded = 1;
    place(w, 2, w.facilities[offer].pos + Vec3{4, 0, 5});
    arm(w, 2);
    w.residentPlans[2].nextCareer = w.time;
    w.careerDecision(2);
    require(w.residents[2].jobSite == workshop && w.residents[2].role == Role::Builder &&
                w.projects[project].worker == 2,
            "Career change abandoned a funded construction contract");
    conserved(w);
  });

  test("Household invitations require consent and do not merge personal property or money", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    Money money = w.accounts[w.residents[0].account].balance;
    auto home = w.residentHomes[1];
    Id group = w.createHousehold(0);
    rejects([&] { w.acceptHousehold(1, group); });
    w.inviteHousehold(0, 1);
    require(w.householdOf(1) == none, "Invitation silently enrolled the resident");
    w.acceptHousehold(1, group);
    require(w.householdOf(0) == group && w.householdOf(1) == group &&
                w.accounts[w.residents[0].account].balance == money && w.residentHomes[1] == home,
            "Membership merged property or money");
    conserved(w);
  });
  test("Strangers, remote invitations and expired offers cannot create membership", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    Id group = w.createHousehold(0);
    rejects([&] { w.inviteHousehold(0, 1); });
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    place(w, 1, {70, 0, 60});
    rejects([&] { w.inviteHousehold(0, 1); });
    place(w, 1, {51, 0, 60});
    w.inviteHousehold(0, 1);
    w.households[group].invitations[1] = w.time - 1;
    rejects([&] { w.acceptHousehold(1, group); });
    conserved(w);
  });
  test("Household membership and a pending invitation survive saves", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    Id group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    auto path = std::filesystem::temp_directory_path() / "mega-household.mdsave";
    w.save(path);
    auto v = World::load(path);
    require(v.householdOf(0) == group && v.households[group].invitations.contains(1),
            "Household state was lost");
    v.acceptHousehold(1, group);
    conserved(v);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".meta.json");
  });
  test("Trusted adults form households after repeated real conversations", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[0].automatic = w.residents[1].automatic = true;
    w.residents[0].aggression = w.residents[1].aggression = .1f;
    w.relationships[1] = {0, 1, .8f, w.time - 3600, 0};
    w.relationships[1].conversations = 7;
    w.talk(0, 1, 1);
    require(w.householdOf(0) != none && w.householdOf(1) == w.householdOf(0),
            "Trusted acquaintances never formed a household");
    conserved(w);
  });
  test("Manual residents are never automatically enrolled by conversation", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[1].automatic = true;
    w.relationships[1] = {0, 1, .8f, w.time - 3600, 0};
    w.relationships[1].conversations = 20;
    w.talk(0, 1, 1);
    require(w.householdOf(0) == none && w.householdOf(1) == none,
            "Conversation commandeered a manual resident");
    conserved(w);
  });
  test("A housemate walks over and physically transfers a spare meal", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[0].aggression = .1f;
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    auto group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    w.acceptHousehold(1, group);
    Id retained = add(w, 0, ItemKind::Food), gift = add(w, 0, ItemKind::Food);
    w.residents[1].hunger = .8f;
    place(w, 1, {65, 0, 60});
    arm(w);
    require(w.householdDecision(0), "Housemate did not plan a real errand");
    require(w.residents[0].task == TaskKind::HouseholdMeet && w.items[gift].carrier == 0,
            "Household meal teleported");
    w.advance(w.residents[0].route.back().time - w.time + .01);
    require(w.items[gift].owner == w.residents[1].account && w.items[gift].carrier == 1 &&
                w.items[retained].carrier == 0,
            "Meal handover failed or took the donor's last meal");
    conserved(w);
  });
  test("Leaving a household cancels a pending gift without confiscating it", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.residents[0].aggression = .1f;
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    auto group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    w.acceptHousehold(1, group);
    add(w, 0, ItemKind::Food);
    Id gift = add(w, 0, ItemKind::Food);
    w.residents[1].hunger = .8f;
    place(w, 1, {65, 0, 60});
    arm(w);
    require(w.householdDecision(0), "No gift journey");
    double until = w.residents[0].route.back().time;
    w.leaveHousehold(1);
    w.advance(until - w.time + .01);
    require(w.items[gift].carrier == 0 && w.residentPlans[0].helpTarget == none,
            "Departed member kept access to belongings");
    conserved(w);
  });
  test("Household shortages motivate budgeted purchases and count pending parcels", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    place(w, 0, w.facilities[f].pos + Vec3{4, 0, 5});
    place(w, 1, w.position(0) + Vec3{1, 0, 0});
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    auto group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    w.acceptHousehold(1, group);
    add(w, 0, ItemKind::Food);
    w.residents[0].hunger = .1f;
    w.residents[1].hunger = .8f;
    arm(w);
    w.householdShopping(0);
    require(w.orders.size() == 1 && w.orders[0].product == ItemKind::Food &&
                w.householdMealDeficit(0) == 0,
            "Household needs or already-purchased supplies ignored");
    conserved(w);
  });
  test("Household membership does not authorize customizing someone else's possessions", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    auto group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    w.acceptHousehold(1, group);
    Id item = add(w, 1, ItemKind::Clothes);
    rejects([&] { w.listItem(0, item, 100); });
    require(w.items[item].owner == w.residents[1].account, "Membership seized private property");
    conserved(w);
  });
  test("Households preserve a successor and remove dead or departing members", [] {
    auto w = small();
    place(w, 0, {50, 0, 60});
    place(w, 1, {51, 0, 60});
    w.relationships[1] = {0, 1, .7f, -3600, 0};
    auto group = w.createHousehold(0);
    w.inviteHousehold(0, 1);
    w.acceptHousehold(1, group);
    w.kill(0);
    w.householdTick();
    require(w.householdOf(0) == none && w.households[group].founder == 1,
            "Death orphaned household leadership");
    w.leaveHousehold(1);
    require(w.households[group].members.empty() && w.households[group].founder == none,
            "Last departure left a phantom member");
    conserved(w);
  });
  test("Malformed duplicate household membership is rejected", [] {
    auto w = small();
    Id a = w.createHousehold(0), b = w.createHousehold(1);
    w.households[b].members.insert(0);
    rejects([&] { w.rebuildHouseholds(); });
    w.households[b].members.erase(0);
    w.rebuildHouseholds();
    w.households[a].invitations[999999] = w.time + 100;
    rejects([&] { w.validate(); });
  });
  test("Autonomous founders fund a real vacant office without spending protected rent", [] {
    auto w = small();
    Id actor = 0;
    for (; actor < 40; ++actor) {
      bool owns = false;
      for (const auto &c : w.companies)
        owns |= c.owner == actor;
      if (!owns)
        break;
    }
    Id office = w.nearestAt({0, 0, 0}, FacilityKind::Office);
    for (auto &f : w.facilities)
      f.askingPrice = 0;
    w.facilities[office].employees.clear();
    w.offerWorkspace(w.facilities[office].manager, office, 3000);
    w.residents[actor].interests[6] = 1;
    place(w, actor, w.facilities[office].pos + Vec3{4, 0, 5});
    w.pay(0, w.residents[actor].account, 1000000, "test-founders-savings");
    arm(w, actor);
    w.residentPlans[actor].nextBusiness = w.time;
    auto before = w.companies.size();
    Id landlord = w.facilities[office].owner;
    Money cash = w.accounts[landlord].balance;
    w.businessDecision(actor);
    require(w.companies.size() == before && !w.leasedWorkspaces.contains(office),
            "Office leased before visiting");
    w.offerWorkspace(w.facilities[office].manager, office, 4000);
    finishWalk(w, actor);
    require(w.companies.size() == before && !w.leasedWorkspaces.contains(office) &&
                w.accounts[landlord].balance == cash,
            "A repriced lease created a company or charged rent");
    w.offerWorkspace(w.facilities[office].manager, office, 3000);
    place(w, actor, w.facilities[office].pos + Vec3{4, 0, 5});
    w.residentPlans[actor].nextBusiness = w.time;
    w.businessDecision(actor);
    finishWalk(w, actor);
    require(w.companies.size() == before + 1 && w.leasedWorkspaces.contains(office),
            "Founder did not create a funded tenant company");
    require(w.accounts[landlord].balance == cash + 3000 &&
                w.accounts[w.residents[actor].account].balance >= w.householdReserve(actor) &&
                w.facilities[office].owner == landlord,
            "Formation invented rent or seized the office");
    w.residentPlans[actor].nextBusiness = w.time;
    w.businessDecision(actor);
    require(w.companies.size() == before + 1, "Founder spawned repeated empty companies");
    conserved(w);
  });
  test(
      "A resumed transport leg for a cancelled parcel ends without phantom pickup or delivery", [] {
        for (auto task : {TaskKind::DeliveryPickup, TaskKind::DeliveryDrop}) {
          auto w = small();
          Id f = shop(w);
          courier(w, f);
          Money before = w.accounts[w.residents[0].account].balance;
          Id order = w.order(0, f, ItemKind::Food);
          w.cancelOrder(order, 0);
          auto &r = w.residents[2];
          place(w, 2, w.facilities[f].pos + Vec3{1.6f, 0, 0});
          r.task = task;
          r.target = order;
          auto news = w.newsSequence;
          w.arrive(2);
          require(w.orders[order].state == OrderState::Cancelled && r.carrying == none &&
                      r.route.empty() && r.task == TaskKind::None && r.activity == Activity::Idle &&
                      w.items[w.orders[order].item].consumed && w.newsSequence == news,
                  "Cancelled transport leg fabricated a handover or interrupted task");
          require(w.accounts[w.residents[0].account].balance == before &&
                      w.accounts[w.orders[order].escrow].balance == 0,
                  "Late cancellation handling changed the real refund");
          rejects([&] { w.pickup(order, 2); });
          conserved(w);
        }
      });
  test("Cancelling an old parcel preserves a courier's real freight and delivery route", [] {
    auto w = small();
    Id f = shop(w);
    courier(w, f);
    Id order = w.order(0, f, ItemKind::Food);
    Id destination = w.nearestAt({0, 0, 0}, FacilityKind::Food);
    w.pay(0, w.operatingAccount(destination), 1000000, "test-supply-capital");
    Id shipment = w.requestStock(w.facilities[destination].manager, destination, 100);
    place(w, 2, w.items[w.freight[shipment].item].pos);
    w.assignFreight(2, shipment);
    place(w, 2, w.items[w.freight[shipment].item].pos);
    w.collectFreight(2, shipment);
    auto &r = w.residents[2];
    Id cargo = r.carrying;
    auto version = r.routeVersion;
    w.cancelOrder(order, 0);
    require(r.carrying == cargo && w.items[cargo].carrier == 2 && r.task == TaskKind::FreightDrop &&
                r.target == shipment && r.routeVersion == version && !r.route.empty(),
            "Parcel cancellation abandoned another real delivery");
    conserved(w);
    int stock = w.facilities[destination].stock;
    place(w, 2, w.facilities[destination].pos + Vec3{0, 0, 1.6f});
    w.deliverFreight(2, shipment);
    require(w.facilities[destination].stock == stock + 100 && r.carrying == none &&
                w.freight[shipment].state == FreightState::Delivered,
            "Preserved freight could not actually reach its client");
    conserved(w);
  });
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
