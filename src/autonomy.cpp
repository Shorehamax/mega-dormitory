#include "mega/world.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
namespace mega {
namespace {
bool canPlan(const World &w, Id id) {
  const auto &r = w.residents.at(id);
  return !w.gameOver && r.automatic && r.alive && r.present && !r.leaving && r.age >= 18 &&
         !r.surrendered && r.activity == Activity::Idle && r.route.empty() && r.queuedAt == none &&
         r.carrying == none && r.bodyCarrying == none && r.ladder < 0 && r.vehicle == none &&
         r.lift == none && r.ambulance == none && r.carriedBy == none && r.medicalDuty == none &&
         !w.inCustody(id) && !w.looseBodies.contains(id) && !w.personalUses.contains(id);
}
bool active(const Order &o) {
  return o.state == OrderState::Waiting || o.state == OrderState::ToPickup ||
         o.state == OrderState::ToCustomer;
}
int held(const World &w, Id id, ItemKind kind) {
  const auto &r = w.residents[id];
  int n = 0;
  for (Id item : r.items) {
    const auto &i = w.items[item];
    if (i.owner == r.account && i.carrier == id && i.kind == kind && !i.consumed &&
        i.reservedAt == none && i.durability > .2f && !w.itemInUse(item))
      ++n;
  }
  return n + w.storedPossessions(id, kind);
}
Money wage(Role role, const Facility &f) {
  if (role == f.staffRole)
    return f.wageOffer;
  return role == Role::Programmer || role == Role::Firefighter ? 1800
         : role == Role::Warden                                ? 1400
                                                               : 900;
}
bool local(const World &w, Id id, Vec3 p, int floors = 12, float distance = 140) {
  auto here = w.position(id);
  return std::abs(here.y - p.y) <= floors * 3 && std::hypot(here.x - p.x, here.z - p.z) <= distance;
}
constexpr Money dailyShoppingLimit = 20000;
constexpr double economicVisitWindow = 7200;
constexpr double maximumCommute = 5400;

Money shoppingRemaining(const World &w, const ResidentPlan &p) {
  return dailyShoppingLimit - (p.day == int(w.time / 86400) ? p.spentToday : 0);
}
Money purchaseBudget(const World &w, Id id, const ResidentPlan &p, ItemKind kind) {
  Money free = w.accounts[w.residents[id].account].balance - w.householdReserve(id);
  if (kind == ItemKind::Fan || kind == ItemKind::RiceCooker || kind == ItemKind::Laptop)
    free -= p.savingsGoal;
  if (kind == ItemKind::Laptop &&
      (w.residents[id].role == Role::Programmer || w.residents[id].role == Role::VideoEditor) &&
      free > 120000 && shoppingRemaining(w, p) > dailyShoppingLimit - 5000)
    return free - 40000;
  return std::min(free, shoppingRemaining(w, p));
}
void recordPurchase(const World &w, ResidentPlan &p, Money cost) {
  if (p.day != int(w.time / 86400)) {
    p.day = int(w.time / 86400);
    p.spentToday = 0;
  }
  p.spentToday += cost;
}
std::pair<Id, Money> shopQuote(const World &w, Id id, ItemKind kind, Money budget, Vec3 from) {
  Id shop = none;
  Money quote = std::numeric_limits<Money>::max();
  int floor = int(std::round(from.y / 3));
  for (auto row = w.floorFacilities.lower_bound(floor - 12);
       row != w.floorFacilities.end() && row->first <= floor + 12; ++row)
    for (Id fid : row->second) {
      const auto &f = w.facilities[fid];
      if (f.kind != FacilityKind::Shop || f.stock <= 0 || !w.operational(fid) ||
          !w.accessAllowed(id, fid) || std::hypot(from.x - f.pos.x, from.z - f.pos.z) > 140)
        continue;
      Money total = World::productPrice(kind) + 200 + Money(std::abs(from.y - f.pos.y)) * 2;
      if (total > budget || total >= quote)
        continue;
      int couriers = 0;
      for (Id worker : f.employees) {
        const auto &c = w.residents[worker];
        if (worker != id && c.alive && c.present && !c.leaving && c.role == Role::Courier &&
            c.jobSite == fid && c.automatic && w.onShift(worker) && !c.surrendered && c.health >= 65 &&
            !w.inCustody(worker))
          ++couriers;
      }
      if (!couriers)
        continue;
      auto backlog = std::count_if(w.orders.begin(), w.orders.end(),
                                   [&](const Order &o) { return o.shop == fid && active(o); });
      if (backlog < couriers * 4) {
        quote = total;
        shop = fid;
      }
    }
  return {shop, quote};
}
bool sellerAvailable(const World &w, Id id) {
  const auto &seller = w.residents[id];
  return seller.alive && seller.present && !seller.leaving && !seller.surrendered &&
         seller.activity != Activity::Sleeping && seller.activity != Activity::Fighting &&
         !w.inCustody(id) && !w.looseBodies.contains(id) && seller.vehicle == none &&
         seller.lift == none && seller.ambulance == none && seller.carriedBy == none;
}
bool canMeetSeller(const World &w, Id buyer, Id seller) {
  return w.near(buyer, w.position(seller), 2.5f) &&
         w.lineOfSight(w.position(buyer) + Vec3{0, 1.3f, 0},
                       w.position(seller) + Vec3{0, 1.3f, 0});
}
void clearTrade(ResidentPlan &p, AutonomyAction action) {
  p.tradeItem = p.seller = none;
  p.tradePrice = 0;
  p.tradeDeadline = 0;
  p.tradeRetries = 0;
  p.action = action;
}
void clearVisit(ResidentPlan &p) {
  p.economicVisit = {};
  p.action = AutonomyAction::VisitChanged;
}
} // namespace
Money World::productPrice(ItemKind kind) {
  switch (kind) {
  case ItemKind::Food:
    return 800;
  case ItemKind::Phone:
    return 15000;
  case ItemKind::Laptop:
    return 65000;
  case ItemKind::Clothes:
    return 2500;
  case ItemKind::Medicine:
    return 2000;
  case ItemKind::Handgun:
    return 120000;
  case ItemKind::Ammunition:
    return 1500;
  case ItemKind::Fan:
    return 5000;
  case ItemKind::Tableware:
    return 1000;
  case ItemKind::RiceCooker:
    return 8000;
  case ItemKind::Tools:
  case ItemKind::Extinguisher:
    return 4500;
  default:
    throw std::runtime_error("Product unavailable");
  }
}
Money World::deliveryPrice(Id buyer, Id shop) const {
  return 200 + Money(std::abs(position(buyer).y - facilities.at(shop).pos.y)) * 2;
}
Money World::householdReserve(Id id) const {
  const auto &r = residents.at(id);
  long double reserve = 6000; // food, water, sanitation and a small medical margin
  Id home = residentHomes.at(id);
  if (home != none && housing[home].owner != r.account)
    reserve += static_cast<long double>(housing[home].rent) * 3 + housing[home].arrears;
  for (const auto &f : facilities)
    if (f.owner == r.account && f.open && !f.demolished)
      reserve += 30000 + static_cast<long double>(f.wageOffer) * std::max(0, f.staffNeeded) * 8;
  auto lockers = storageByAccount.find(r.account);
  if (lockers != storageByAccount.end())
    for (Id lease : lockers->second) {
      const auto &l = storageLeases[lease];
      reserve += l.arrears + (!l.released ? l.dailyRent * 3 : 0);
    }
  return Money(std::clamp(reserve, 6000.L, 1000000000000.L));
}
void World::householdShopping(Id id) {
  if (!canPlan(*this, id))
    return;
  auto &r = residents[id];
  auto &p = residentPlans[id];
  if (time < p.nextShopping)
    return;
  p.nextShopping = time + 7200 + (id % 7) * 300;
  p.reserve = householdReserve(id);
  recordPurchase(*this, p, 0);
  if (p.order != none && std::size_t(p.order) < orders.size() && active(orders[p.order])) {
    p.action = AutonomyAction::WaitingDelivery;
    return;
  }
  p.order = none;
  // Existing player-issued orders still count when an NPC is put on autopilot.
  for (const auto &o : orders)
    if (o.buyer == id && active(o)) {
      p.order = o.id;
      p.action = AutonomyAction::WaitingDelivery;
      return;
    }
  Money cash = accounts[r.account].balance;
  Money available = std::min(cash - p.reserve, shoppingRemaining(*this, p));
  if (available < 1000) {
    p.action = AutonomyAction::Essentials;
    return;
  }
  std::optional<ItemKind> desired;
  if (r.health < 80 && !held(*this, id, ItemKind::Medicine))
    desired = ItemKind::Medicine;
  else if (!held(*this, id, ItemKind::Food) && r.hunger > .3f)
    desired = ItemKind::Food;
  else if (householdMealDeficit(id) > 0 && held(*this, id, ItemKind::Food) < 3)
    desired = ItemKind::Food;
  else if (held(*this, id, ItemKind::Clothes) < 2 &&
           (r.outfit == none || items[r.outfit].cleanliness < .65f ||
            items[r.outfit].durability < .3f))
    desired = ItemKind::Clothes;
  else if (!held(*this, id, ItemKind::Phone) && !held(*this, id, ItemKind::Laptop))
    desired = ItemKind::Phone;
  else if (held(*this, id, ItemKind::Food) && !held(*this, id, ItemKind::Tableware))
    desired = ItemKind::Tableware;
  else if (!held(*this, id, ItemKind::Fan) && r.interests[1] > .6f &&
           purchaseBudget(*this, id, p, ItemKind::Fan) > 10000)
    desired = ItemKind::Fan;
  else if (!held(*this, id, ItemKind::RiceCooker) && held(*this, id, ItemKind::Tableware) &&
           r.interests[0] > .7f && cash > p.reserve + p.savingsGoal + 40000)
    desired = ItemKind::RiceCooker;
  else if (held(*this, id, ItemKind::Food) < 2)
    desired = ItemKind::Food;
  else if ((r.role == Role::Programmer || r.role == Role::VideoEditor) &&
           !held(*this, id, ItemKind::Laptop) &&
           purchaseBudget(*this, id, p, ItemKind::Laptop) >= productPrice(ItemKind::Laptop) + 500)
    desired = ItemKind::Laptop;
  if (!desired) {
    p.action = AutonomyAction::Saving;
    return;
  }
  p.wanted = *desired;
  available = purchaseBudget(*this, id, p, *desired);
  Money retail = productPrice(*desired);
  // Real second-hand stock is compared before paying for a new parcel.
  Id offer = none;
  Money best = std::min(available, retail * 9 / 10);
  for (Id offerId : itemOffers) {
    const auto &i = items[offerId];
    if (i.kind == *desired && i.askingPrice > 0 && i.askingPrice <= best && i.seller != none &&
        i.seller != id && !i.consumed && i.reservedAt == none && i.durability >= .35f &&
        i.stolenFrom == none && i.owner == residents[i.seller].account && i.carrier == i.seller &&
         sellerAvailable(*this, i.seller) && !itemInUse(i.id) &&
        residents[i.seller].outfit != i.id && local(*this, id, position(i.seller), 4, 80)) {
      offer = i.id;
      best = i.askingPrice;
    }
  }
  if (offer != none) {
    p.tradeItem = offer;
    p.seller = items[offer].seller;
    p.tradePrice = best;
    p.tradeDeadline = time + 1800;
    p.tradeRetries = 0;
    p.action = AutonomyAction::Trading;
    try {
      if (canMeetSeller(*this, id, p.seller))
        finishAutonomyTrade(id);
      else
        travel(id, position(p.seller), TaskKind::TradeMeet, p.seller);
    } catch (const std::runtime_error &) {
      clearTrade(p, AutonomyAction::TradeCancelled);
    }
    return;
  }
  if (!hasDevice(id)) {
    Id terminal = serviceChoice(id, FacilityKind::Terminal);
    p.action = AutonomyAction::NeedConnection;
    if (terminal != none && local(*this, id, facilities[terminal].pos)) {
      const auto &f = facilities[terminal];
      if (shopQuote(*this, id, *desired, available - f.price * 5, f.pos).first == none) {
        p.action = available < retail + 200 + f.price * 5 ? AutonomyAction::Essentials
                                                         : AutonomyAction::NoSupply;
        return;
      }
      try {
        travel(id, f.pos, TaskKind::ShoppingTerminal, terminal);
      } catch (const std::runtime_error &) {
        p.action = AutonomyAction::NoSupply;
      }
    }
    return;
  }
  auto [shop, quote] = shopQuote(*this, id, *desired, available, position(id));
  if (shop == none) {
    p.action = available < retail + 200 ? AutonomyAction::Essentials : AutonomyAction::NoSupply;
    return;
  }
  try {
    p.order = order(id, shop, *desired);
    recordPurchase(*this, p, quote);
    p.action = AutonomyAction::Ordered;
  } catch (const std::runtime_error &) {
    p.action = AutonomyAction::NoSupply;
  }
}
void World::finishShoppingTerminal(Id id, Id terminal) {
  auto found = residentPlans.find(id);
  if (found == residentPlans.end() || !canPlan(*this, id))
    return;
  auto &p = found->second;
  p.nextShopping = time + 900;
  p.action = AutonomyAction::NeedConnection;
  const auto &f = facilities[terminal];
  const auto &r = residents[id];
  int desiredCount = p.wanted == ItemKind::Clothes || p.wanted == ItemKind::Food ? 2 : 1;
  if (hasDevice(id) || held(*this, id, p.wanted) >= desiredCount ||
      std::any_of(orders.begin(), orders.end(), [&](const Order &o) {
        return o.buyer == id && active(o);
      })) {
    p.nextShopping = time;
    return;
  }
  if (f.kind != FacilityKind::Terminal || r.thirst > .9f || r.hunger > .95f || r.health < 65)
    return;
  Money fee = f.price * 5;
  Money budget = purchaseBudget(*this, id, p, p.wanted);
  if (budget < productPrice(p.wanted) + 200 + fee) {
    p.action = AutonomyAction::Essentials;
    return;
  }
  auto [shop, quote] = shopQuote(*this, id, p.wanted, budget - fee, position(id));
  if (shop == none) {
    p.action = AutonomyAction::NoSupply;
    return;
  }
  try {
    useTerminal(id, terminal, 5);
    recordPurchase(*this, p, fee);
    p.order = order(id, shop, p.wanted);
    recordPurchase(*this, p, quote);
    p.action = AutonomyAction::Ordered;
  } catch (const std::runtime_error &) {
    // Another visit cannot charge us for an occupied computer.
  }
}
void World::finishAutonomyTrade(Id id) {
  auto found = residentPlans.find(id);
  if (found == residentPlans.end())
    return;
  auto &p = found->second;
  auto &r = residents.at(id);
  if (!canPlan(*this, id) || p.tradeItem == none || p.seller == none ||
      time > p.tradeDeadline || std::size_t(p.tradeItem) >= items.size() ||
      !sellerAvailable(*this, p.seller) || r.thirst > .9f || r.hunger > .95f) {
    clearTrade(p, AutonomyAction::TradeCancelled);
    return;
  }
  auto &i = items[p.tradeItem];
  if (i.seller != p.seller || i.askingPrice != p.tradePrice || i.askingPrice <= 0 ||
      i.askingPrice > purchaseBudget(*this, id, p, i.kind) || i.reservedAt != none ||
      i.carrier != p.seller || i.owner != residents[p.seller].account || i.consumed ||
      i.durability < .35f || itemInUse(i.id) || residents[p.seller].outfit == i.id) {
    clearTrade(p, AutonomyAction::TradeCancelled);
    return;
  }
  if (!canMeetSeller(*this, id, p.seller)) {
    if (++p.tradeRetries > 3 || !local(*this, id, position(p.seller), 4, 80)) {
      clearTrade(p, AutonomyAction::TradeCancelled);
      return;
    }
    try {
      travel(id, position(p.seller), TaskKind::TradeMeet, p.seller);
    } catch (const std::runtime_error &) {
      clearTrade(p, AutonomyAction::TradeCancelled);
    }
    return;
  }
  try {
    buyItem(id, p.tradeItem);
    recordPurchase(*this, p, p.tradePrice);
    clearTrade(p, AutonomyAction::Received);
  } catch (const std::runtime_error &) {
    clearTrade(p, AutonomyAction::TradeCancelled);
  }
}
void World::interruptEconomicErrand(Id id) {
  auto &r = residents.at(id);
  if (r.task != TaskKind::EconomicVisit && r.task != TaskKind::TradeMeet &&
      r.task != TaskKind::ShoppingTerminal)
    return;
  auto found = residentPlans.find(id);
  if (found != residentPlans.end()) {
    auto &p = found->second;
    if (r.task == TaskKind::EconomicVisit)
      clearVisit(p);
    else if (r.task == TaskKind::TradeMeet)
      clearTrade(p, AutonomyAction::TradeCancelled);
    else if (r.task == TaskKind::ShoppingTerminal) {
      p.nextShopping = std::max(p.nextShopping, time + 900);
      p.action = AutonomyAction::NeedConnection;
    }
  }
  r.pos = position(id);
  r.route.clear();
  ++r.routeVersion;
  r.task = TaskKind::None;
  r.target = none;
  r.activity = Activity::Idle;
}
namespace {
bool committedToJob(const World &w, Id id) {
  const auto &r = w.residents[id];
  if (w.activeOfficeOrders.contains(id) || w.builderCommitted(id))
    return true;
  if (r.role == Role::Courier)
    return std::any_of(w.orders.begin(), w.orders.end(),
                       [&](const Order &o) { return o.courier == id && active(o); }) ||
           std::any_of(w.freight.begin(), w.freight.end(),
                       [&](const Freight &f) { return f.worker == id && !f.finished(); });
  if (r.role == Role::TowDriver || r.role == Role::Repairer)
    return std::any_of(w.vehicleJobs.begin(), w.vehicleJobs.end(), [&](const VehicleJob &j) {
      return j.worker == id && j.state != VehicleJobState::Complete &&
             j.state != VehicleJobState::Cancelled;
    }) || std::any_of(w.repairs.begin(), w.repairs.end(),
                      [&](const Repair &j) { return j.worker == id && !j.complete; });
  return std::any_of(w.projects.begin(), w.projects.end(), [&](const Project &j) {
           return j.worker == id && j.state == ProjectState::Working;
         }) ||
         std::any_of(w.expansions.begin(), w.expansions.end(),
                     [&](const Expansion &j) { return j.worker == id && !j.complete; }) ||
         std::any_of(w.housingWorks.begin(), w.housingWorks.end(), [&](const HousingWork &j) {
           return j.worker == id && (j.state == ProjectState::Funded ||
                                     j.state == ProjectState::Working);
         }) ||
         std::any_of(w.repairs.begin(), w.repairs.end(),
                     [&](const Repair &j) { return j.worker == id && !j.complete; });
}

std::vector<Role> jobRoles(const Facility &f) {
  std::vector<Role> roles;
  if (f.staffNeeded && f.staffRole != Role::Unemployed)
    roles.push_back(f.staffRole);
  auto add = [&](Role role) {
    if (std::find(roles.begin(), roles.end(), role) == roles.end())
      roles.push_back(role);
  };
  switch (f.kind) {
  case FacilityKind::FireStation:
    add(Role::Firefighter);
    break;
  case FacilityKind::Garbage:
  case FacilityKind::Morgue:
  case FacilityKind::Crematorium:
    add(Role::Cleaner);
    break;
  case FacilityKind::Infirmary:
    add(Role::Medic);
    add(Role::Pilot);
    [[fallthrough]];
  case FacilityKind::Jail:
    add(Role::Warden);
    break;
  case FacilityKind::Shop:
    add(Role::Courier);
    break;
  case FacilityKind::Workshop:
    add(Role::Builder);
    add(Role::Repairer);
    add(Role::TowDriver);
    break;
  case FacilityKind::Office:
    add(Role::Programmer);
    add(Role::VideoEditor);
    add(Role::Administrator);
    break;
  default:
    break;
  }
  return roles;
}
std::vector<double> jobShifts(const Facility &f) {
  if (f.openHours >= 24)
    return {6, 14, 22};
  if (f.openHours >= 16)
    return {f.opensAt, std::fmod(f.opensAt + f.openHours - 8, 24.)};
  if (f.openHours >= 8)
    return {f.opensAt};
  return {};
}
bool viableWorkplace(const World &w, Id fid) {
  const auto &f = w.facilities[fid];
  return f.open && !f.demolished && !w.activeFires.contains(fid) && f.condition >= .1f &&
         w.dangerAt(f.pos) <= .02f;
}
bool vacancy(const World &w, const EconomicVisit &job) {
  const auto &f = w.facilities[job.facility];
  if (!f.hiring || !viableWorkplace(w, f.id) ||
      w.operatingAccount(f.id) != job.counterparty || wage(job.role, f) != job.price)
    return false;
  int capacity = f.kind != FacilityKind::Office && f.staffRole == job.role
                     ? std::max(1, f.staffNeeded)
                     : f.stations;
  int occupied = 0;
  Money payroll = 0;
  for (Id employee : f.employees) {
    const auto &other = w.residents[employee];
    if (!other.alive || !other.present || other.jobSite != f.id ||
        other.employer != job.counterparty)
      continue;
    payroll += other.hourlyWage * 8;
    if ((f.kind == FacilityKind::Office || other.role == job.role) &&
        (World::inHours(job.shiftStart * 3600, other.routine.shiftStart, other.routine.shiftHours) ||
         World::inHours(other.routine.shiftStart * 3600, job.shiftStart, 8)))
      ++occupied;
  }
  if (occupied >= capacity)
    return false;
  Id company = w.companyForAccount(job.counterparty);
  return w.accounts[job.counterparty].balance >=
         job.price * 8 + (company == none ? payroll : w.companyReserve(company));
}
Vec3 visitPoint(const World &w, Id fid) {
  return w.accessible(w.facilities[fid].pos + Vec3{0, 0, -1.6f});
}
bool startVisit(World &w, Id id, EconomicVisit visit) {
  auto &p = w.residentPlans.at(id);
  try {
    Vec3 entrance = visitPoint(w, visit.facility);
    visit.expires = w.time + economicVisitWindow;
    if (w.near(id, entrance, .75f)) {
      p.economicVisit = visit;
      w.finishEconomicVisit(id, visit.facility);
      return p.action != AutonomyAction::VisitChanged;
    }
    w.travel(id, entrance, TaskKind::EconomicVisit, visit.facility);
    p.economicVisit = visit;
    if (w.residents[id].route.back().time > visit.expires) {
      w.interruptEconomicErrand(id);
      return false;
    }
    return true;
  } catch (const std::runtime_error &) {
    clearVisit(p);
    return false;
  }
}
Money operatingBuffer(const Facility &f) {
  return 30000 + f.wageOffer * std::max(0, f.staffNeeded) * 8;
}
Money startupCapital(const Facility &f, Money rent) {
  return std::max<Money>(200000, rent * 14 + f.wageOffer * 24);
}
bool unencumbered(const World &w, Id facility) {
  return !w.leasedWorkspaces.contains(facility) &&
         std::none_of(w.projects.begin(), w.projects.end(), [&](const Project &j) {
           return j.facility == facility && j.state != ProjectState::Completed;
         });
}
bool officeAvailable(const World &w, const Facility &f) {
  return f.kind == FacilityKind::Office && f.condition >= .7f && viableWorkplace(w, f.id) &&
         unencumbered(w, f.id) &&
         std::none_of(f.employees.begin(), f.employees.end(), [&](Id worker) {
           const auto &r = w.residents[worker];
           return r.alive && r.present && r.jobSite == f.id;
         });
}
bool ownsCompany(const World &w, Id id) {
  return std::any_of(w.companies.begin(), w.companies.end(),
                     [=](const Company &c) { return c.owner == id; });
}
double estimatedBusinessReturn(const World &w, const Facility &f) {
  if (f.kind == FacilityKind::Locker) {
    double income = 0;
    for (const auto &lease : w.storageLeases)
      if (lease.facility == f.id && lease.active && !lease.released)
        income += lease.dailyRent;
    return income;
  }
  Money unitCost = 0;
  switch (f.kind) {
  case FacilityKind::Food:
  case FacilityKind::Cafe:
    unitCost = 140;
    break;
  case FacilityKind::Shop:
    unitCost = 180;
    break;
  case FacilityKind::Water:
    unitCost = 3;
    break;
  case FacilityKind::Toilet:
    unitCost = 2;
    break;
  case FacilityKind::Laundry:
  case FacilityKind::Shower:
  case FacilityKind::Washbasin:
    unitCost = 10;
    break;
  default:
    return 0;
  }
  if (f.stock < 20)
    return 0;
  double customers = std::min(double(f.queue.size() + f.serving.size()) * f.openHours,
                              f.stations * f.openHours * 3600 / f.duration);
  return customers * (f.price - unitCost) - double(f.staffNeeded) * f.wageOffer * f.openHours;
}
} // namespace

void World::careerDecision(Id id) {
  if (residents.at(id).age >= 70)
    return;
  if (!canPlan(*this, id))
    return;
  const auto &r = residents[id];
  auto &p = residentPlans[id];
  if (time < p.nextCareer || (r.jobSite != none && time - p.lastCareer < 86400) ||
      committedToJob(*this, id))
    return;
  p.nextCareer = time + 21600 + id % 1800;
  auto claim = r.routine.wageClaims.find(r.employer);
  double owed = r.routine.unpaidWages + (claim == r.routine.wageClaims.end() ? 0 : claim->second);
  bool unhappy = r.jobSite == none || r.role == Role::Unemployed ||
                 !viableWorkplace(*this, r.jobSite) || owed > r.hourlyWage * 8;
  if (unhappy)
    p.action = AutonomyAction::JobSeeking;
  struct Candidate {
    EconomicVisit job;
    double fit = 0;
  };
  std::vector<Candidate> candidates;
  Vec3 home = residentHomes[id] == none ? position(id) : homePosition(residentHomes[id]);
  int floor = int(std::round(home.y / 3));
  for (auto row = floorFacilities.lower_bound(floor - 12);
       row != floorFacilities.end() && row->first <= floor + 12; ++row)
    for (Id fid : row->second) {
      const auto &f = facilities[fid];
      if (!f.hiring || fid == r.jobSite || !local(*this, id, f.pos) ||
          !viableWorkplace(*this, fid))
        continue;
      Candidate best;
      for (Role role : jobRoles(f)) {
        Money offered = wage(role, f);
        if (offered <= 0 || (!unhappy && offered < Money(r.hourlyWage * 1.35)))
          continue;
        int interest = role == Role::Programmer    ? 6
                       : role == Role::VideoEditor ? 3
                       : role == Role::Courier     ? 5
                       : role == Role::Chef        ? 0
                                                     : 1;
        double fit = offered * (1 + .25 * r.interests[interest] + .15 * jobSkill(id, role));
        for (double shift : jobShifts(f)) {
          EconomicVisit job{EconomicVisitKind::Interview, fid, operatingAccount(fid), role,
                            offered, shift};
          if (fit > best.fit && vacancy(*this, job))
            best = {job, fit};
        }
      }
      if (best.job.facility != none) {
        best.fit -= length(home - f.pos) / walkingSpeed(id) * 5;
        candidates.push_back(best);
      }
    }
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const Candidate &a, const Candidate &b) { return a.fit > b.fit; });
  // Try actual connections in rank order; distant or disconnected floors are not vacancies.
  for (const auto &candidate : candidates) {
    try {
      auto commute = walkingRoute(id, home, visitPoint(*this, candidate.job.facility));
      if (commute.back().time - time <= maximumCommute && startVisit(*this, id, candidate.job))
        return;
    } catch (const std::runtime_error &) {
      // No safe route from home to this site.
    }
  }
}

void World::businessDecision(Id id) {
  if (!canPlan(*this, id))
    return;
  auto &p = residentPlans[id];
  if (time < p.nextBusiness || p.economicVisit.facility != none)
    return;
  p.nextBusiness = time + 86400 + (id % 7) * 3600;
  p.savingsTarget = none;
  p.savingsGoal = 0;
  const auto &r = residents[id];
  Money free = accounts[r.account].balance - householdReserve(id);
  struct Investment {
    EconomicVisit visit;
    Money funds = 0;
    double score = 0;
  };
  std::vector<Investment> choices;
  int floor = int(std::round(position(id).y / 3));
  bool wantsOffice = r.interests[6] >= .65f && hasDevice(id) && !ownsCompany(*this, id);
  for (auto row = floorFacilities.lower_bound(floor - 8);
       row != floorFacilities.end() && row->first <= floor + 8; ++row)
    for (Id fid : row->second) {
      const auto &f = facilities[fid];
      if (!viableWorkplace(*this, fid) || !local(*this, id, f.pos, 8, 180))
        continue;
      if (f.kind == FacilityKind::Office) {
        auto offer = workspaceOffers.find(fid);
        if (wantsOffice && offer != workspaceOffers.end() && officeAvailable(*this, f) &&
            local(*this, id, f.pos, 4, 120)) {
          Money rent = offer->second;
          choices.push_back({{EconomicVisitKind::Lease, fid, f.owner, Role::Unemployed, rent},
                             startupCapital(f, rent) + 200000, 0});
        }
      } else if (f.owner != r.account && f.askingPrice > 0 && f.askingPrice <= 1000000000000LL &&
                 f.openHours > 0 && f.condition >= .5f && unencumbered(*this, fid)) {
        double ratio = estimatedBusinessReturn(*this, f) / f.askingPrice;
        if (ratio > 0)
          choices.push_back(
              {{EconomicVisitKind::Purchase, fid, f.owner, Role::Unemployed, f.askingPrice},
               f.askingPrice + operatingBuffer(f), ratio});
      }
    }
  std::stable_sort(choices.begin(), choices.end(), [](const Investment &a, const Investment &b) {
    return a.score != b.score ? a.score > b.score : a.funds < b.funds;
  });
  for (const auto &choice : choices) {
    if (free >= choice.funds) {
      if (startVisit(*this, id, choice.visit))
        return;
    } else if (p.savingsTarget == none) {
      try {
        auto route = walkingRoute(id, position(id), visitPoint(*this, choice.visit.facility));
        if (route.back().time - time <= economicVisitWindow) {
          p.savingsTarget = choice.visit.facility;
          p.savingsGoal = choice.funds;
        }
      } catch (const std::runtime_error &) {
        // A disconnected listing is not a savings objective.
      }
    }
  }
}

void World::finishEconomicVisit(Id id, Id fid) {
  auto found = residentPlans.find(id);
  if (found == residentPlans.end() || found->second.economicVisit.facility != fid)
    return;
  auto &p = found->second;
  EconomicVisit visit = p.economicVisit;
  clearVisit(p);
  const auto &r = residents[id];
  if (!canPlan(*this, id) || time > visit.expires || !viableWorkplace(*this, fid) ||
      r.thirst > .9f || r.hunger > .95f || r.health < 65 || r.bladder > .95f ||
      r.energy < .25f || onShift(id) || sleepTime(id))
    return;
  try {
    const auto &f = facilities[fid];
    Vec3 entrance = visitPoint(*this, fid);
    if (!near(id, entrance, .75f) ||
        !lineOfSight(position(id) + Vec3{0, 1.3f, 0}, entrance + Vec3{0, 1.3f, 0}))
      return;
    if (visit.kind == EconomicVisitKind::Interview) {
      auto roles = jobRoles(f);
      auto shifts = jobShifts(f);
      if (r.jobSite == fid || committedToJob(*this, id) ||
          std::find(roles.begin(), roles.end(), visit.role) == roles.end() ||
          std::find(shifts.begin(), shifts.end(), visit.shiftStart) == shifts.end() ||
          !vacancy(*this, visit))
        return;
      chooseJob(id, visit.role, fid);
      auto &worker = residents[id];
      worker.hourlyWage = visit.price;
      worker.routine.shiftStart = visit.shiftStart;
      worker.routine.sleepStart = std::fmod(visit.shiftStart + (visit.shiftStart >= 20 ? 10 : 14), 24);
      p.lastCareer = time;
      p.action = AutonomyAction::JobAccepted;
      log("autonomy.job_changed", id, fid);
      return;
    }
    if (f.owner != visit.counterparty || !unencumbered(*this, fid))
      return;
    Money free = accounts[r.account].balance - householdReserve(id);
    if (visit.kind == EconomicVisitKind::Purchase) {
      // Demand can move while the buyer walks. Keep the quote only while the operating
      // business and the actual asking price still match.
      if (f.askingPrice != visit.price || f.openHours <= 0 || f.condition < .5f ||
          (f.kind != FacilityKind::Locker && f.stock < 20) ||
          free < visit.price + operatingBuffer(f))
        return;
      buyFacility(id, fid);
      p.action = AutonomyAction::Invested;
      log("autonomy.invested", id, fid);
    } else {
      auto offer = workspaceOffers.find(fid);
      if (offer == workspaceOffers.end() || offer->second != visit.price ||
          !officeAvailable(*this, f) || ownsCompany(*this, id))
        return;
      Money capital = startupCapital(f, offer->second);
      if (free < capital + 200000)
        return;
      // Lease preconditions are checked before capital changes hands; no other actor can
      // take the listing between these two operations in the simulation event.
      Id company = foundCompany(id, "Studio " + std::to_string(companies.size() + 1), capital);
      leaseWorkspace(id, company, fid);
      companies[company].autoExpand = true;
      facilities[fid].hiring = true;
      p.action = AutonomyAction::Founded;
      log("autonomy.founded", id, company);
    }
    p.lastBusiness = fid;
    p.savingsTarget = none;
    p.savingsGoal = 0;
  } catch (const std::runtime_error &) {
    // Invalidated offers settle nothing; the resident can reconsider on a later pass.
  }
}
bool World::autonomyDecision(Id id) {
  if (!canPlan(*this, id))
    return false;
  auto [found, inserted] = residentPlans.try_emplace(id);
  auto &p = found->second;
  if (inserted) {
    p.nextShopping = time + (std::uint64_t(id) * 137 % 21600);
    p.nextCareer = time + (std::uint64_t(id) * 113 % 3600);
    p.nextBusiness = time + (std::uint64_t(id) * 251 % 86400);
    p.nextListing = time + id % 1800;
  }
  auto &r = residents[id];
  p.reserve = householdReserve(id);
  // An interrupted route (fire, medical transport, player movement) is never
  // permission to accept the old quote from wherever the actor ended up.
  if (p.economicVisit.facility != none)
    clearVisit(p);
  if (householdSupplyDecision(id))
    return true;
  if (householdSupplyActive(p.supply))
    return false; // Off-duty waiting leaves time for other routines, not a competing purchase.
  if (p.tradeItem != none) {
    finishAutonomyTrade(id);
    if (!r.route.empty())
      return true;
  }
  // Change into an actually owned clean spare and send dirty spare garments through laundry.
  if (r.outfit != none && items[r.outfit].cleanliness < .3f)
    for (Id item : r.items)
      if (items[item].kind == ItemKind::Clothes && items[item].cleanliness > .6f &&
          items[item].owner == r.account && items[item].carrier == id && !items[item].consumed &&
          items[item].reservedAt == none && items[item].durability > .2f) {
        changeClothes(id, item);
        break;
      }
  if (time >= p.nextListing) {
    p.nextListing = time + 86400;
    for (Id item : r.items) {
      const auto &i = items[item];
      bool retail = i.kind == ItemKind::Phone || i.kind == ItemKind::Laptop ||
                    i.kind == ItemKind::Fan || i.kind == ItemKind::Tableware ||
                    i.kind == ItemKind::RiceCooker || i.kind == ItemKind::Clothes;
      if (retail && i.owner == r.account && i.carrier == id && !i.consumed &&
          i.reservedAt == none && i.askingPrice == 0 && i.durability > .35f && i.id != r.outfit &&
          i.stolenFrom == none && !itemInUse(item)) {
        // Other open ads don't count as essentials. Keep a good unlisted copy
        // (including one clean spare in addition to the clothes being worn).
        auto retained = std::count_if(r.items.begin(), r.items.end(), [&](Id other) {
          const auto &spare = items[other];
          return other != item && spare.kind == i.kind && spare.owner == r.account &&
                 spare.carrier == id && !spare.consumed && spare.reservedAt == none &&
                 spare.askingPrice == 0 && spare.durability > .35f && spare.stolenFrom == none &&
                 !itemInUse(other) &&
                 (i.kind != ItemKind::Clothes || (other != r.outfit && spare.cleanliness > .6f));
        });
        if (!retained)
          continue;
        try {
          listItem(id, item,
                   std::max<Money>(100, Money(productPrice(i.kind) * (.4 + .2 * r.interests[5]) *
                                               i.durability)));
          p.action = AutonomyAction::Listed;
        } catch (const std::runtime_error &) {
        }
        break;
      }
    }
  }
  if (storageDecision(id))
    return true;
  if (householdDecision(id))
    return true;
  householdShopping(id);
  if (!r.route.empty())
    return true;
  if (p.order != none && active(orders[p.order]) && orders[p.order].courier != none &&
      time - orders[p.order].placed < 1800 &&
      local(*this, id, position(orders[p.order].courier), 4, 60)) {
    // Remain available for a nearby handover, without delaying work, sleep or urgent needs.
    p.action = AutonomyAction::WaitingDelivery;
    return true;
  }
  careerDecision(id);
  businessDecision(id);
  return !r.route.empty();
}
bool World::canHandOverDelivery(Id courier, Id buyer) const {
  const auto &r = residents[buyer];
  return r.alive && r.present && r.lift == none && r.vehicle == none && r.ambulance == none &&
         r.carriedBy == none && r.ladder < 0 && !looseBodies.contains(buyer) &&
         near(courier, position(buyer)) &&
         lineOfSight(position(courier) + Vec3{0, 1.3f, 0},
                     position(buyer) + Vec3{0, 1.3f, 0});
}
bool World::routeDelivery(Id oid, bool handover) {
  auto &o = orders.at(oid);
  if (o.state != OrderState::ToCustomer || o.courier == none)
    return false;
  auto &courier = residents[o.courier];
  const auto &buyer = residents[o.buyer];
  if (!courier.alive || !buyer.alive || !buyer.present || courier.carrying != o.item ||
      courier.surrendered || courier.activity == Activity::Jailed ||
      courier.activity == Activity::Restrained || courier.activity == Activity::Escorted ||
      courier.lift != none || courier.ambulance != none || courier.carriedBy != none ||
      courier.medicalDuty != none || courier.vehicle != none || looseBodies.contains(courier.id))
    return false;
  Vec3 goal = position(o.buyer);
  bool reachable = buyer.lift == none && buyer.vehicle == none && buyer.ladder < 0 &&
                   buyer.ambulance == none && buyer.carriedBy == none &&
                   !looseBodies.contains(o.buyer) &&
                   std::abs(goal.y - std::round(goal.y / 3) * 3) < .15f;
  if (reachable) {
    if (handover && canHandOverDelivery(courier.id, buyer.id)) {
      deliver(oid, courier.id);
      return true;
    }
    try {
      // A blocked corner can project both actors onto different sides of a wall.
      // Wait for a new rendezvous instead of polling via zero-length arrivals.
      if (!near(courier.id, goal, .25f) && !near(courier.id, accessible(goal), .25f)) {
        travel(courier.id, goal, TaskKind::DeliveryDrop, oid);
        return true;
      }
    } catch (const std::runtime_error &) { /* Wait for an accessible rendezvous. */
    }
  }
  stopWalking(courier.id);
  courier.activity = Activity::Idle;
  return false;
}
void World::dispatchOrder(Id oid) {
  auto &o = orders.at(oid);
  if (o.state != OrderState::Waiting || !operational(o.shop))
    return;
  std::vector<std::pair<float, Id>> available;
  for (Id id : facilities[o.shop].employees) {
    const auto &r = residents[id];
    if (id != o.buyer && r.automatic && r.alive && r.present && !r.leaving &&
        r.role == Role::Courier && r.jobSite == o.shop && onShift(id) && r.carrying == none &&
        r.bodyCarrying == none && r.route.empty() && r.queuedAt == none && !r.surrendered &&
        r.medicalDuty == none && r.ambulance == none && r.carriedBy == none && r.lift == none &&
        r.vehicle == none && !looseBodies.contains(id) && r.health >= 65 && r.hunger < .85f &&
        r.thirst < .85f && r.energy > .25f &&
        (r.activity == Activity::Idle || r.activity == Activity::Working))
      available.push_back({length(position(id) - facilities[o.shop].pos), id});
  }
  std::sort(available.begin(), available.end());
  for (auto [distance, id] : available) {
    (void)distance;
    try {
      assignDelivery(oid, id);
      return;
    } catch (const std::runtime_error &) {
    }
  }
}
void World::releaseDeliveryPickup(Id oid) {
  auto &o = orders.at(oid);
  if (o.state != OrderState::ToPickup || o.courier == none)
    return;
  auto &old = residents[o.courier];
  if (old.task == TaskKind::DeliveryPickup && old.target == oid)
    stopWalking(old.id);
  if (auto lift = liftJourneys.find(old.id); lift != liftJourneys.end() &&
      lift->second.task == TaskKind::DeliveryPickup && lift->second.target == oid) {
    if (old.lift == none) {
      cancelLift(old.id);
      stopWalking(old.id);
    } else
      liftJourneys.erase(lift);
  }
  // The parcel and the money are still reserved for the same order. A rider may
  // finish a suspended transport leg; its old arrival cannot collect this parcel.
  o.courier = none;
  o.state = OrderState::Waiting;
  if (residents[o.buyer].automatic)
    recordPlanChange(o.buyer, PlanChange::CourierChanged, o.shop);
}
void World::orderTick() {
  for (auto &o : orders) {
    if ((o.state == OrderState::Waiting || o.state == OrderState::ToPickup) &&
         (!residents[o.buyer].alive || !residents[o.buyer].present || residents[o.buyer].leaving ||
         facilities[o.shop].demolished || time - o.placed > 86400)) {
      cancelOrder(o.id, o.buyer);
      continue;
    }
    if (o.state == OrderState::ToPickup && o.courier != none) {
      const auto &c = residents[o.courier];
      if (!c.alive || !c.present || c.leaving || c.role != Role::Courier || c.surrendered ||
          inCustody(c.id) || c.ambulance != none || c.carriedBy != none ||
          (c.automatic && (!onShift(c.id) || c.health < 65 || c.thirst > 1 ||
                           c.hunger > 1.05f || c.energy < .2f ||
                           c.activity == Activity::Fighting || looseBodies.contains(c.id))))
        releaseDeliveryPickup(o.id);
    }
    if (o.state == OrderState::ToCustomer) {
      bool missing = o.courier == none || !residents[o.courier].alive ||
                     !residents[o.courier].present || items[o.item].carrier != o.courier ||
                     residents[o.courier].carrying != o.item || !residents[o.buyer].alive ||
                      !residents[o.buyer].present || residents[o.buyer].leaving ||
                      time - o.placed > 172800;
      if (missing) {
        if (o.courier != none && residents[o.courier].carrying == o.item) {
          auto &courier = residents[o.courier];
          items[o.item].pos = position(courier.id);
          items[o.item].carrier = none;
          courier.carrying = none;
           if (courier.task == TaskKind::DeliveryDrop)
             stopWalking(courier.id);
        }
        o.state = OrderState::Lost;
      }
    }
    if (o.state == OrderState::Lost && accounts[o.escrow].balance > 0) {
      // The shipped goods still belong to the buyer; only the unearned delivery fee is refunded.
      Money goods = std::min(o.price, accounts[o.escrow].balance);
      pay(o.escrow, operatingAccount(o.shop), goods, "lost-parcel-product-settlement");
      pay(o.escrow, residents[o.buyer].present ? residents[o.buyer].account : 0,
          accounts[o.escrow].balance, "lost-parcel-delivery-refund");
       if (auto plan = residentPlans.find(o.buyer);
           plan != residentPlans.end() && plan->second.order == o.id) {
         plan->second.action = AutonomyAction::ParcelLost;
         plan->second.nextShopping = std::min(plan->second.nextShopping, time + 600);
       }
      log("autonomy.parcel_lost", o.courier, o.buyer);
    }
  }
}
std::string autonomyKey(AutonomyAction action) {
  static const char *keys[] = {
      "autonomy.saving",      "autonomy.essentials",   "autonomy.ordered",
      "autonomy.waiting",     "autonomy.connection",   "autonomy.trading",
      "autonomy.job_seeking", "autonomy.job_accepted", "autonomy.invested",
      "autonomy.no_supply",   "autonomy.shared",       "autonomy.trade_cancelled",
      "autonomy.received",    "autonomy.cancelled",    "autonomy.parcel_lost",
      "household.errand",     "autonomy.founded",      "autonomy.listed",
      "autonomy.sold",        "autonomy.visit_changed"};
  static_assert(std::size(keys) == std::size_t(AutonomyAction::VisitChanged) + 1);
  if (int(action) < 0 || std::size_t(action) >= std::size(keys))
    throw std::runtime_error("Invalid resident decision");
  return keys[int(action)];
}
void World::validateAutonomy() const {
  for (const auto &[id, p] : residentPlans) {
    auto ref = [&](Id x, std::size_t count) {
      return x == none || (x >= 0 && std::size_t(x) < count);
    };
    if (int(p.lastChange) < 0 || int(p.lastChange) > int(PlanChange::CourierChanged) ||
        !ref(p.changedFacility, facilities.size()) || !ref(p.skippedService, facilities.size()) ||
        !std::isfinite(p.changedAt) || p.changedAt < 0 || p.changedAt > time ||
        !std::isfinite(p.serviceRetryAt) || p.serviceRetryAt < 0 ||
        p.serviceRetryAt > time + 900)
      throw std::runtime_error("Invalid resident replanning record");
    const auto &visit = p.economicVisit;
    if (int(visit.kind) < 0 || int(visit.kind) > int(EconomicVisitKind::Lease) ||
        !ref(visit.facility, facilities.size()) || !ref(visit.counterparty, accounts.size()) ||
        !std::isfinite(visit.expires) || visit.expires < 0 ||
        visit.expires > time + economicVisitWindow + .01 || !std::isfinite(visit.shiftStart) ||
        visit.shiftStart < 0 || visit.shiftStart >= 24 ||
        int(visit.role) < 0 || int(visit.role) > int(Role::TowDriver) ||
        ((visit.kind == EconomicVisitKind::Interview) != (visit.role != Role::Unemployed)) ||
        ((visit.kind == EconomicVisitKind::None) != (visit.facility == none)) ||
        ((visit.facility == none) != (visit.counterparty == none)) ||
        visit.price < 0 || visit.price > 1000000000000LL ||
        ((visit.facility == none) != (visit.price == 0)) ||
        !ref(p.savingsTarget, facilities.size()) || p.savingsGoal < 0 ||
        p.savingsGoal > 2000000000000LL || ((p.savingsTarget == none) != (p.savingsGoal == 0)))
      throw std::runtime_error("Invalid economic plan");
    if (id < 0 || std::size_t(id) >= residents.size() || !ref(p.order, orders.size()) ||
        !ref(p.plannedLeisure, facilities.size()) || !std::isfinite(p.nextDaily) ||
        p.nextDaily < 0 || !std::isfinite(p.nextRecreation) || p.nextRecreation < 0 ||
        !ref(p.tradeItem, items.size()) || !ref(p.seller, residents.size()) ||
        !ref(p.storageItem, items.size()) || !ref(p.storageGroup, households.size()) ||
        !std::isfinite(p.storageDeadline) || p.storageDeadline < 0 ||
        !std::isfinite(p.nextStorage) || p.nextStorage < 0 || !std::isfinite(p.nextEstate) ||
        p.nextEstate < 0 || !ref(p.lastBusiness, facilities.size()) ||
        !ref(p.supply, householdSupplies.size()) ||
        (p.supply != none &&
         (!householdSupplyActive(p.supply) || householdSupplies[p.supply].buyer != id)) ||
        !ref(p.helpTarget, residents.size()) || !std::isfinite(p.nextHousehold) ||
        p.nextHousehold < 0 || !std::isfinite(p.helpDeadline) || p.helpDeadline < 0 ||
        p.helpRetries < 0 || p.helpRetries > 3 || p.reserve < 0 || p.reserve > 1000000000000LL ||
        p.spentToday < 0 || p.spentToday > 1000000000 || p.tradePrice < 0 ||
        p.tradePrice > 100000000 || p.day < -1 || p.day > int(time / 86400) || p.tradeRetries < 0 ||
        p.tradeRetries > 3 || int(p.wanted) < 0 || int(p.wanted) > int(ItemKind::RiceCooker) ||
         int(p.action) < 0 || int(p.action) > int(AutonomyAction::VisitChanged) ||
        !std::isfinite(p.nextShopping) || p.nextShopping < 0 || !std::isfinite(p.nextCareer) ||
        p.nextCareer < 0 || !std::isfinite(p.nextBusiness) || p.nextBusiness < 0 ||
        !std::isfinite(p.nextListing) || p.nextListing < 0 || !std::isfinite(p.tradeDeadline) ||
        p.tradeDeadline < 0 || !std::isfinite(p.lastCareer) || p.lastCareer < -86400 ||
        p.lastCareer > time || (p.order != none && orders[p.order].buyer != id) ||
        ((p.tradeItem == none) != (p.seller == none)))
      throw std::runtime_error("Invalid resident plan");
  }
}
} // namespace mega
