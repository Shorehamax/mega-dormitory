#include "mega/world.hpp"
#include <algorithm>
#include <cmath>
namespace mega {
bool World::hasDevice(Id id) const {
  const auto &r = residents.at(id);
  if (!r.alive || !r.present)
    return false;
  for (Id i : r.items)
    if (i >= 0 && std::size_t(i) < items.size() && !items[i].consumed &&
        items[i].owner == r.account && items[i].carrier == id && items[i].durability > 0 &&
        (items[i].kind == ItemKind::Phone || items[i].kind == ItemKind::Laptop))
      return true;
  if (r.terminal == none || r.terminalUntil <= time)
    return false;
  const auto &terminal = facilities.at(r.terminal);
  return operational(r.terminal) && accessAllowed(id, r.terminal) &&
         (terminal.kind == FacilityKind::Terminal ||
          (terminal.kind == FacilityKind::Office && r.employer == operatingAccount(r.terminal))) &&
         near(id, terminal.pos, terminal.kind == FacilityKind::Office ? 3.f : 1.8f);
}
void World::useTerminal(Id id, Id fid, double minutes) {
  auto &r = residents.at(id);
  auto &f = facilities.at(fid);
  if (!r.alive || !r.present || !operational(fid) || !accessAllowed(id, fid) ||
      !near(id, f.pos, f.kind == FacilityKind::Office ? 3.f : 1.8f) ||
      !(f.kind == FacilityKind::Terminal || f.kind == FacilityKind::Office) ||
      !std::isfinite(minutes) || minutes <= 0 || minutes > 120)
    throw std::runtime_error("Computer unavailable");
  if (f.kind == FacilityKind::Office && r.employer != operatingAccount(fid))
    throw std::runtime_error("This is an employee computer");
  int occupied = 0;
  for (const auto &other : residents)
    if (other.id != id && other.alive && other.present && other.terminal == fid &&
        other.terminalUntil > time && near(other.id, f.pos, 3))
      ++occupied;
  if (occupied >= f.stations)
    throw std::runtime_error("Computer unavailable");
  Money cost = f.kind == FacilityKind::Office ? 0 : Money(std::ceil(minutes)) * f.price;
  pay(r.account, operatingAccount(fid), cost, "computer-access");
  r.terminal = fid;
  r.terminalUntil = time + minutes * 60;
}
void World::changeClothes(Id id, Id garment) {
  auto &r = residents.at(id);
  auto &i = items.at(garment);
  if (householdSupplyReserved(garment))
    throw std::runtime_error("coord.reserved");
  if (!r.alive || !r.present || i.kind != ItemKind::Clothes || i.owner != r.account ||
      i.carrier != id || i.reservedAt != none || i.consumed || r.activity == Activity::Using)
    throw std::runtime_error("Clothing unavailable");
  r.outfit = garment;
}
void World::sendMessage(Id from, Id to, const std::string &text) {
  if (!hasDevice(from) || residents[from].activity == Activity::Sleeping || to < 0 ||
      std::size_t(to) >= residents.size() || !residents[to].alive || !residents[to].present ||
      text.empty() || text.size() > 2000)
    throw std::runtime_error("history.error.delivery");
  Message message;
  message.from = from;
  message.to = to;
  message.time = time;
  message.text = text;
  messages.push_back(std::move(message));
  unreadInformation[to].push_back(messages.size() - 1);
  log("message.sent", from, to);
}
Id World::order(Id buyer, Id shop, ItemKind product) {
  if (!hasDevice(buyer))
    throw std::runtime_error("A phone, laptop or paid computer is required");
  auto &f = facilities.at(shop);
  if (facilityStructuralHold(shop))
    throw std::runtime_error("facility.structural_hold");
  if (!f.open || f.kind != FacilityKind::Shop || f.stock <= 0)
    throw std::runtime_error("Shop out of stock");
  if (product != ItemKind::Food && product != ItemKind::Phone && product != ItemKind::Laptop &&
      product != ItemKind::Medicine && product != ItemKind::Tools && product != ItemKind::Handgun &&
      product != ItemKind::Ammunition && product != ItemKind::Extinguisher &&
      product != ItemKind::Fan && product != ItemKind::Tableware &&
      product != ItemKind::RiceCooker && product != ItemKind::Clothes)
    throw std::runtime_error("Product unavailable");
  Money price = productPrice(product);
  Money fee = deliveryPrice(buyer, shop);
  if (accounts[residents[buyer].account].balance < price + fee)
    throw std::runtime_error("Insufficient funds");
  Order o;
  o.id = static_cast<Id>(orders.size());
  o.buyer = buyer;
  o.shop = shop;
  o.price = price;
  o.deliveryFee = fee;
  o.product = product;
  o.placed = time;
  o.escrow = account("Order escrow " + std::to_string(o.id));
  pay(residents[buyer].account, o.escrow, price + fee, "order-escrow");
  --f.stock;
  Item item;
  item.id = static_cast<Id>(items.size());
  item.kind = product;
  item.quantity = product == ItemKind::Ammunition ? 12 : 1;
  item.owner = residents[buyer].account;
  item.pos = f.pos;
  item.order = o.id;
  o.item = item.id;
  items.push_back(item);
  orders.push_back(o);
  log("order.placed", buyer, o.id);
  dispatchOrder(o.id);
  return o.id;
}
void World::assignDelivery(Id oid, Id courier) {
  auto &o = orders.at(oid);
  auto &r = residents.at(courier);
  if (o.state != OrderState::Waiting || r.role != Role::Courier || !r.alive || !r.present ||
      r.carrying != none || r.task == TaskKind::DeliveryPickup ||
      r.activity == Activity::Fighting || r.activity == Activity::Jailed)
    throw std::runtime_error("Courier unavailable");
  if (std::any_of(orders.begin(), orders.end(), [&](const Order &other) {
        return other.id != oid && other.courier == courier &&
               (other.state == OrderState::ToPickup || other.state == OrderState::ToCustomer);
      }))
    throw std::runtime_error("Courier already has a parcel assignment");
  travel(courier, facilities[o.shop].pos + Vec3{1.6f, 0, 0}, TaskKind::DeliveryPickup, oid);
  o.courier = courier;
  o.state = OrderState::ToPickup;
}
void World::pickup(Id oid, Id courier) {
  auto &o = orders.at(oid);
  auto &r = residents.at(courier);
  if (o.courier != courier || o.state != OrderState::ToPickup || !r.alive || !r.present ||
      !near(courier, items[o.item].pos) || r.carrying != none || airborneItems.contains(o.item))
    throw std::runtime_error("Courier must reach the parcel");
  if (!operational(o.shop)) {
    releaseDeliveryPickup(oid);
    return;
  }
  r.carrying = o.item;
  items[o.item].carrier = courier;
  o.state = OrderState::ToCustomer;
  routeDelivery(oid, false);
  log("delivery.picked_up", courier, o.buyer);
}
void World::deliver(Id oid, Id courier) {
  auto &o = orders.at(oid);
  auto &r = residents.at(courier);
  auto &buyer = residents.at(o.buyer);
  if (o.state != OrderState::ToCustomer || o.courier != courier || r.carrying != o.item ||
      items[o.item].carrier != courier || !r.alive || !buyer.alive || !buyer.present ||
      !canHandOverDelivery(courier, o.buyer))
    throw std::runtime_error("Physical handover to the recipient is required");
  pay(o.escrow, operatingAccount(o.shop), o.price, "product-sale");
  pay(o.escrow, r.account, o.deliveryFee, "delivery-pay");
  items[o.item].carrier = o.buyer;
  items[o.item].pos = position(o.buyer);
  buyer.items.push_back(o.item);
  r.carrying = none;
  o.state = OrderState::Delivered;
  o.delivered = time;
  if (auto plan = residentPlans.find(o.buyer);
      plan != residentPlans.end() && plan->second.order == o.id)
    plan->second.action = AutonomyAction::Received;
  r.activity = Activity::Idle;
  r.task = TaskKind::None;
  log("delivery.completed", courier, o.buyer);
}
void World::cancelOrder(Id oid, Id buyer) {
  auto &o = orders.at(oid);
  if (o.buyer != buyer || (o.state != OrderState::Waiting && o.state != OrderState::ToPickup))
    throw std::runtime_error("Order cannot be cancelled after pickup");
  pay(o.escrow, residents[buyer].present ? residents[buyer].account : 0, o.price + o.deliveryFee,
      "order-refund");
  ++facilities[o.shop].stock;
  items[o.item].consumed = true;
  o.state = OrderState::Cancelled;
  if (auto plan = residentPlans.find(o.buyer);
      plan != residentPlans.end() && plan->second.order == o.id) {
    plan->second.action = AutonomyAction::Cancelled;
    plan->second.nextShopping = std::min(plan->second.nextShopping, time + 600);
  }
  if (o.courier != none) {
    auto &r = residents[o.courier];
    // Cancelling an uncollected parcel must not discard another physical job or cargo.
    // Suspended transport legs finish normally; arrive() recognizes the cancelled order.
    if (r.task == TaskKind::DeliveryPickup && r.target == oid) {
      r.pos = position(r.id);
      r.route.clear();
      ++r.routeVersion;
      r.task = TaskKind::None;
      r.activity = Activity::Idle;
    }
  }
}
void World::chooseJob(Id id, Role role, Id fid) {
  auto &r = residents.at(id);
  auto &f = facilities.at(fid);
  if (!r.alive || !r.present || r.age < 18 || (r.automatic && r.age >= 70) ||
      !f.open || r.carrying != none || r.vehicle != none ||
      r.activity == Activity::Jailed || role == Role::Unemployed || activeFires.contains(fid))
    throw std::runtime_error("Cannot start this job");
  if (!f.hiring && r.jobSite != fid)
    throw std::runtime_error("This employer is not hiring");
  bool ok =
      (role == Role::Courier && f.kind == FacilityKind::Shop) ||
      (role == Role::Firefighter && f.kind == FacilityKind::FireStation) ||
      (role == Role::Warden && f.kind == FacilityKind::Jail) ||
      (role == Role::Cleaner &&
       (f.kind == FacilityKind::Garbage || f.kind == FacilityKind::Morgue ||
        f.kind == FacilityKind::Crematorium)) ||
      ((role == Role::Builder || role == Role::Repairer || role == Role::TowDriver) &&
       f.kind == FacilityKind::Workshop) ||
      ((role == Role::VideoEditor || role == Role::Programmer || role == Role::Administrator) &&
       f.kind == FacilityKind::Office) ||
      ((role == Role::Medic || role == Role::Pilot || role == Role::Warden) &&
       f.kind == FacilityKind::Infirmary) ||
      (f.staffNeeded && role == f.staffRole);
  if (!ok)
    throw std::runtime_error("Workplace does not offer this job");
  clockOut(id);
  if (r.jobSite != none)
    std::erase(facilities[r.jobSite].employees, id);
  r.role = role;
  r.jobSite = fid;
  if (std::find(f.employees.begin(), f.employees.end(), id) == f.employees.end())
    f.employees.push_back(id);
  r.routine.shiftStart = f.openHours == 24 ? 6 : f.opensAt;
  if (f.kind == FacilityKind::Office)
    r.routine.shiftStart = 9;
  r.routine.shiftHours = 8;
  r.routine.sleepStart = 22;
  r.routine.daysOff = f.kind == FacilityKind::Office ? 96 : 0;
  r.employer = operatingAccount(fid);
  r.hourlyWage = role == Role::Warden                                    ? 1400
                 : role == Role::Programmer || role == Role::Firefighter ? 1800
                                                                         : 900;
  log("job.accepted", id, fid);
}
void World::buyFacility(Id id, Id fid) {
  auto &r = residents.at(id);
  auto &f = facilities.at(fid);
  if (!r.alive || !r.present || f.askingPrice <= 0 || f.owner == r.account)
    throw std::runtime_error("Facility is not for sale");
  if (activeFires.contains(fid))
    throw std::runtime_error("Resolve the active fire before changing this property");
  if (leasedWorkspaces.contains(fid))
    throw std::runtime_error("Return the leased workspace before selling its property");
  for (const auto &p : projects)
    if (p.facility == fid && p.state != ProjectState::Completed)
      throw std::runtime_error(
          "Finish the existing construction contract before selling this facility");
  pay(r.account, f.owner, f.askingPrice, "facility-purchase");
  workspaceOffers.erase(fid);
  if (f.kind == FacilityKind::Office)
    changeOfficeEmployer(fid, r.account);
  for (Id employee : f.employees)
    clockOut(employee);
  f.owner = r.account;
  for (Id employee : f.employees)
    residents[employee].employer = f.owner;
  f.manager = id;
  f.askingPrice = 0;
  log("facility.purchased", id, fid);
}
void World::subscribeLift(Id id, Id fid) {
  auto &f = facilities.at(fid);
  auto &r = residents.at(id);
  if (!r.alive || !r.present ||
      (f.kind != FacilityKind::Elevator && f.kind != FacilityKind::Ramp &&
       f.kind != FacilityKind::FreightLift) ||
      !f.open)
    throw std::runtime_error("Lift unavailable");
  pay(r.account, f.owner, f.subscriptionPrice, "lift-subscription");
  f.subscribers[id] = std::max(time, f.subscribers[id]) + 30 * 86400;
}
void World::payLift(Id id, Id fid, int destination) {
  auto &f = facilities.at(fid);
  auto &r = residents.at(id);
  int current = int(std::round(position(id).y / 3));
  if (!r.alive || !r.present ||
      (f.kind != FacilityKind::Elevator && f.kind != FacilityKind::Ramp &&
       f.kind != FacilityKind::FreightLift) ||
      !f.open || std::find(f.stops.begin(), f.stops.end(), current) == f.stops.end() ||
      std::find(f.stops.begin(), f.stops.end(), destination) == f.stops.end())
    throw std::runtime_error("Lift does not serve these floors");
  Id payer = r.account;
  if ((f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift) && r.vehicle != none &&
      vehicles[r.vehicle].towTruck && r.employer == vehicles[r.vehicle].owner)
    payer = r.employer;
  if (!f.whitelist.contains(id) && !(f.subscribers.contains(id) && f.subscribers.at(id) > time) &&
      payer != f.owner) {
    auto plan = residentPlans.find(id);
    HouseholdSupply *support = nullptr;
    if (payer == r.account && plan != residentPlans.end()) {
      auto &p = plan->second;
      if (r.automatic && p.plannedLeisure != none &&
          accounts[payer].balance - f.price - facilities[p.plannedLeisure].price <
              householdReserve(id))
        throw std::runtime_error("daily.savings");
      if (householdSupplyActive(p.supply)) {
        support = &householdSupplies[p.supply];
        if (p.day != int(time / 86400)) {
          p.day = int(time / 86400);
          p.spentToday = 0;
        }
        Money purchase =
            support->item == none && support->order == none ? productPrice(support->kind) + 200 : 0;
        if (f.price + purchase > support->budget - support->spent ||
            f.price > 20000 - p.spentToday ||
            accounts[payer].balance - f.price < householdReserve(id))
          throw std::runtime_error("coord.funds");
      }
    }
    pay(payer, f.owner, f.price, "lift-fare");
    if (support) {
      support->spent += f.price;
      plan->second.spentToday += f.price;
    }
  }
  log("lift.access_paid", id, fid);
}
Money World::housingPrice(int floor) const {
  if (floor < 0 || floor >= config.floors)
    throw std::runtime_error("Invalid floor");
  std::map<FacilityKind, int> closest;
  for (auto &f : facilities)
    if (f.open) {
      int d = std::abs(f.floor - floor);
      if (!closest.contains(f.kind) || d < closest[f.kind])
        closest[f.kind] = d;
    }
  double amenity = 0;
  for (auto kind :
       {FacilityKind::Food, FacilityKind::Water, FacilityKind::Toilet, FacilityKind::Shop,
        FacilityKind::Office, FacilityKind::Infirmary, FacilityKind::Cinema, FacilityKind::Pool})
    if (closest.contains(kind))
      amenity += std::exp(-closest[kind] / 2.5) * .25;
  return Money(std::llround(200000 * (1 + amenity)));
}
void World::repriceHousing() {
  std::map<int, Money> cache;
  for (auto &h : housing)
    if (h.active) {
      if (!cache.contains(h.floor))
        cache[h.floor] = housingPrice(h.floor);
      h.price = cache[h.floor]; /* Existing rents remain contracted; this is the
                                   next listing's price. */
      if (h.tenant == none)
        h.rent = h.price / 100;
    }
}
void World::rentHome(Id id, Id unit) {
  leaseHome(id, unit, id);
}
void World::rentDependentHome(Id guardian, Id child, Id unit) {
  const auto &bed = housing.at(unit);
  Vec3 where = homePosition(unit);
  if (guardian == none || guardianOf(child) != guardian ||
      !near(guardian, where, 2.5f) || dangerAt(where) > .02f ||
      std::abs(supportHeight(where, where.y + .15f) - where.y) > .15f ||
      dependentFunds(guardian, child) < bed.rent)
    throw std::runtime_error("family.care_no_bed");
  leaseHome(child, unit, guardian);
}
void World::leaseHome(Id id, Id unit, Id payer) {
  auto &r = residents.at(id);
  auto &h = housing.at(unit);
  if (!r.alive || !r.present || !h.active || (h.tenant != none && h.tenant != id))
    throw std::runtime_error("Home unavailable");
  if (homeStructuralHold(unit))
    throw std::runtime_error("housing.structural_hold");
  for (const auto &p : housingWorks)
    if (p.home == unit && p.kind == HousingWorkKind::RemoveBed &&
        (p.state == ProjectState::Funded || p.state == ProjectState::Working))
      throw std::runtime_error("This bed is reserved for removal");
  if (h.tenant == id)
    return;
  pay(residents[payer].account, h.owner, h.rent, "housing-rent");
  Id old = residentHomes.at(id);
  if (old != none)
    housing[old].tenant = none;
  h.tenant = id;
  h.paidUntil = time + 86400;
  h.arrears = 0;
  residentHomes[id] = unit;
  r.home = h.floor;
  log("housing.rented", id, unit);
}
void World::buyHome(Id id, Id unit) {
  auto &r = residents.at(id);
  auto &h = housing.at(unit);
  if (!r.alive || !r.present || !h.active || !h.listed || h.owner == r.account)
    throw std::runtime_error("Home not for sale");
  pay(r.account, h.owner, h.price, "housing-purchase");
  h.owner = r.account;
  h.listed = false;
  log("housing.bought", id, unit);
}
Id World::commissionVideo(Id worker, Id client, Id employer, Money budget) {
  auto &r = residents.at(worker);
  if (r.role != Role::VideoEditor || r.employer != employer || !r.alive || !r.present ||
      budget < 1000 || client < 1 || std::size_t(client) >= accounts.size() ||
      accounts[client].balance < budget)
    throw std::runtime_error("Invalid work commission");
  VideoJob j;
  j.id = static_cast<Id>(videos.size());
  j.worker = worker;
  j.client = client;
  j.employer = employer;
  j.budget = budget;
  j.deadline = time + 8 * 3600;
  j.escrow = account("Video commission escrow");
  pay(client, j.escrow, budget, "commission-escrow");
  videos.push_back(j);
  return j.id;
}
float World::scoreVideo(const std::vector<int> &clips) const {
  if (clips.empty() || clips.size() > 6)
    return 0;
  std::set<int> seen;
  float score = 0;
  for (int c : clips) {
    if (c < 0 || c > 5 || !seen.insert(c).second)
      return 0;
    score += 8;
  }
  if (clips.front() == 0)
    score += 15;
  if (clips.back() == 5)
    score += 15;
  for (std::size_t i = 1; i < clips.size(); ++i)
    if (clips[i] > clips[i - 1])
      score += 4;
  if (seen.contains(1) && seen.contains(2) && seen.contains(3))
    score += 10;
  return std::min(100.f, score);
}
void World::submitVideo(Id id, const std::vector<int> &clips) {
  auto &v = videos.at(id);
  auto &r = residents.at(v.worker);
  if (v.submitted || !r.alive || !r.present || r.role != Role::VideoEditor ||
      r.employer != v.employer || !hasDevice(v.worker) ||
      !near(v.worker, facilities[r.jobSite].pos))
    throw std::runtime_error("Reach your workplace with computer access");
  v.score = scoreVideo(clips) * (time > v.deadline ? .65f : 1.f);
  Money revenue = Money(v.budget * v.score / 100), wage = revenue / 3;
  pay(v.escrow, v.employer, revenue - wage, "video-project-revenue");
  pay(v.escrow, r.account, wage, "video-project-pay");
  pay(v.escrow, v.client, v.budget - revenue, "quality-refund");
  v.timeline = clips;
  v.submitted = true;
  log("video.submitted", v.worker, id);
}
static std::map<Id, Id> projectTenancies(const World &w, int floor) {
  std::map<Id, Id> tenancies;
  auto homes = w.floorHomes.find(floor);
  if (homes == w.floorHomes.end())
    return tenancies;
  for (Id id : homes->second) {
    const auto &h = w.housing[id];
    if (h.active && h.tenant != none && w.residents[h.tenant].alive && w.residents[h.tenant].present)
      tenancies.emplace(id, h.tenant);
  }
  return tenancies;
}
static std::set<Id> projectParties(const World &w, const Project &p,
                                 const std::map<Id, Id> &tenancies) {
  std::set<Id> parties;
  for (const auto &entry : tenancies)
    parties.insert(entry.second);
  const auto &f = w.facilities[p.facility];
  if (f.owner == w.dormAccount || f.owner == w.residents[p.owner].account ||
      w.directsCompany(p.owner, w.companyForAccount(f.owner), true))
    return parties;
  auto notify = [&](Id resident) {
    if (resident != none && w.residents[resident].alive && w.residents[resident].present)
      parties.insert(resident);
  };
  Id company = w.companyForAccount(f.owner);
  if (company != none)
    notify(w.companyController(company));
  else
    for (const auto &resident : w.residents)
      if (resident.account == f.owner) {
        notify(resident.id);
        break;
      }
  notify(p.noticedLease == none ? f.manager : w.workspaceLeases[p.noticedLease].manager);
  return parties;
}
bool World::projectNoticeCurrent(Id id) const {
  const auto &p = projects.at(id);
  const auto &f = facilities[p.facility];
  auto tenancies = projectTenancies(*this, f.floor);
  auto lease = leasedWorkspaces.find(f.id);
  Id activeLease = lease == leasedWorkspaces.end() ? none : lease->second;
  if (activeLease != p.noticedLease ||
      (activeLease != none &&
       companyController(workspaceLeases[activeLease].company) != p.leaseRepresentative))
    return false;
  return (p.noticedTitle == none ||
          (p.noticedTitle == f.owner && p.noticedTenancies == tenancies)) &&
         p.affected == projectParties(*this, p, tenancies);
}
void World::issueProjectNotice(Project &p) {
  const auto &f = facilities[p.facility];
  if (p.noticedTitle != f.owner)
    p.ownerBuyout = p.demolition && f.owner != dormAccount &&
                            f.owner != residents[p.owner].account &&
                            !directsCompany(p.owner, companyForAccount(f.owner), true)
                        ? std::clamp(f.askingPrice, Money(0), Money(1000000000))
                        : 0;
  auto lease = leasedWorkspaces.find(f.id);
  Id activeLease = lease == leasedWorkspaces.end() ? none : lease->second;
  if (p.noticedLease != activeLease)
    p.leaseOffer = activeLease == none ? 0 : 3 * workspaceLeases[activeLease].dailyRent;
  p.noticedLease = activeLease;
  p.leaseRepresentative =
      activeLease == none ? none : companyController(workspaceLeases[activeLease].company);
  p.leaseAccepted = p.leaseRefused = false;
  p.leaseDemand = -1;
  p.noticedTitle = f.owner;
  p.noticedTenancies = projectTenancies(*this, f.floor);
  p.affected = projectParties(*this, p, p.noticedTenancies);
  p.compensation = Money(p.affected.size()) * p.offer;
  p.consented.clear();
  p.refused.clear();
  p.demands.clear();
}
Id World::proposeProject(Id owner, Id fid, bool demolition, Money budget) {
  return proposeProject(owner, fid, demolition, budget, false);
}
Id World::proposeLeasedDemolition(Id actor, Id facility, Money budget) {
  return proposeProject(actor, facility, true, budget, true);
}
Id World::proposeProject(Id owner, Id fid, bool demolition, Money budget, bool negotiateLease) {
  auto &r = residents.at(owner);
  auto &f = facilities.at(fid);
  if (f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift)
    throw std::runtime_error("traffic.error.road_work");
  bool owns = f.owner == r.account || directsCompany(owner, companyForAccount(f.owner), true);
  if (!r.alive || !r.present || f.demolished || (!owns && owner != dormOwner) || budget < 10000 ||
      budget > 1000000000000LL)
    throw std::runtime_error("Permission and a real budget are required");
  if (activeFires.contains(fid))
    throw std::runtime_error("Resolve the active fire before changing this property");
  if ((leasedWorkspaces.contains(fid) || storageFacilityBusy(fid)) != negotiateLease)
    throw std::runtime_error("An active workspace lease must end before renovation or demolition");
  for (auto &existing : projects)
    if (existing.facility == fid && existing.state != ProjectState::Completed)
      throw std::runtime_error("A project is already active at this facility");
  Id workshop = nearestAt(f.pos, FacilityKind::Workshop);
  if (!demolition && workshop == none)
    throw std::runtime_error("structure.error.workshop");
  if (!demolition && budget <= 20000)
    throw std::runtime_error("build.error.funding");
  Project p;
  p.id = static_cast<Id>(projects.size());
  p.owner = owner;
  p.facility = fid;
  p.budget = budget;
  p.demolition = demolition;
  p.source = workshop;
  if (workshop != none)
    p.contractor = operatingAccount(workshop);
  p.materials = demolition ? 0 : 1;
  p.escrow = account("Construction escrow");
  p.state = ProjectState::AwaitingConsent;
  issueProjectNotice(p);
  projects.push_back(p);
  log("construction.proposed", owner, p.id);
  return p.id;
}
void World::consentProject(Id id, Id resident) {
  replyProjectNotice(id, resident, true);
}
void World::replyProjectNotice(Id id, Id resident, bool accepts) {
  auto &p = projects.at(id);
  if (p.state != ProjectState::AwaitingConsent || !p.affected.contains(resident) ||
      !residents.at(resident).alive || !residents.at(resident).present)
    throw std::runtime_error("structure.error.permission");
  if (!projectNoticeCurrent(id))
    throw std::runtime_error("build.notice_changed");
  if (p.noticedTitle == none) {
    p.noticedTitle = facilities[p.facility].owner;
    p.noticedTenancies = projectTenancies(*this, facilities[p.facility].floor);
  }
  if (accepts) {
    p.consented.insert(resident);
    p.refused.erase(resident);
  } else {
    p.consented.erase(resident);
    p.refused.insert(resident);
  }
}
void World::counterProjectNotice(Id id, Id resident, Money demand) {
  if (demand < 0 || demand > 1000000000)
    throw std::runtime_error("structure.error.offer");
  replyProjectNotice(id, resident, false);
  projects[id].demands[resident] = demand;
}
void World::reviseProjectPropertyOffer(Id owner, Id id, Money buyout, Money leaseOffer) {
  auto &p = projects.at(id);
  const auto &r = residents.at(owner);
  if (p.state != ProjectState::AwaitingConsent || !p.demolition || p.owner != owner ||
      !r.alive || !r.present || !projectNoticeCurrent(id) ||
      buyout < 0 || buyout > 1000000000 || leaseOffer < 0 || leaseOffer > 1000000000 ||
      (buyout != 0 && p.noticedTitle == projectPayer(id)) ||
      (leaseOffer != 0 && p.noticedLease == none))
    throw std::runtime_error("structure.error.offer");
  if (buyout != p.ownerBuyout) {
    p.ownerBuyout = buyout;
    p.consented.clear();
    p.refused.clear();
  }
  if (leaseOffer != p.leaseOffer) {
    p.leaseOffer = leaseOffer;
    p.leaseAccepted = p.leaseRefused = false;
    if (p.leaseRepresentative != none && p.leaseRepresentative != player &&
        residents[p.leaseRepresentative].automatic) {
      const auto &lease = workspaceLeases[p.noticedLease];
      if (directsCompany(p.leaseRepresentative, lease.company, true)) {
        Money minimum = std::max(7 * lease.dailyRent, p.leaseDemand);
        if (leaseOffer >= minimum)
          replyProjectLease(id, p.leaseRepresentative, true);
        else
          replyProjectLease(id, p.leaseRepresentative, false, minimum);
      }
    }
  }
}
void World::replyProjectLease(Id id, Id actor, bool accepts, Money demand) {
  auto &p = projects.at(id);
  if (p.state != ProjectState::AwaitingConsent || p.noticedLease == none ||
      p.leaseRepresentative != actor || !projectNoticeCurrent(id) ||
      !directsCompany(actor, workspaceLeases[p.noticedLease].company, true) ||
      demand < -1 || demand > 1000000000 || (accepts && demand != -1))
    throw std::runtime_error("structure.error.permission");
  p.leaseAccepted = accepts;
  p.leaseRefused = !accepts;
  p.leaseDemand = demand;
}
void World::offerCompensation(Id owner, Id id, Money offer) {
  auto &p = projects.at(id);
  const auto &r = residents.at(owner);
  const auto &f = facilities[p.facility];
  if (p.owner != owner || !r.alive || !r.present || p.state != ProjectState::AwaitingConsent ||
      (owner != dormOwner && f.owner != r.account &&
       !directsCompany(owner, companyForAccount(f.owner), true)) ||
      offer < p.offer || offer > 1000000000)
    throw std::runtime_error("structure.error.offer");
  if (!projectNoticeCurrent(id)) {
    issueProjectNotice(p);
  } else {
    if (p.noticedTitle == none) {
      p.noticedTitle = f.owner;
      p.noticedTenancies = projectTenancies(*this, f.floor);
    }
    if (offer > p.offer)
      p.refused.clear();
  }
  p.offer = offer;
  p.compensation = offer * Money(p.affected.size());
  for (Id who : p.affected) {
    const auto &party = residents[who];
    if (who == player || !party.automatic || p.consented.contains(who) || !party.alive ||
        !party.present)
      continue;
    Money required = 5000 + Money(party.aggression * 15000);
    Id home = residentHomes[who];
    if (home != none)
      required += housing[home].rent * 3;
    if (f.owner == party.account || (f.owner != dormAccount && f.manager == who) ||
        directsCompany(who, companyForAccount(f.owner), true))
      required = std::max(required, std::max(Money(2000000), f.askingPrice));
    auto demand = p.demands.find(who);
    if (demand != p.demands.end())
      required = std::max(required, demand->second);
    Money offered = offer;
    if (f.owner == party.account || directsCompany(who, companyForAccount(f.owner), true))
      offered += p.ownerBuyout;
    if (offered >= required) {
      p.consented.insert(who);
      p.refused.erase(who);
    } else {
      p.refused.insert(who);
      p.demands[who] = std::min(required, Money(1000000000));
    }
  }
  log("construction.offer", owner, id);
}
Id World::projectPayer(Id id) const {
  const auto &p = projects.at(id);
  if (p.payer != none)
    return p.payer;
  if (p.newConstruction)
    return facilities[p.facility].owner;
  Id company = companyForAccount(facilities[p.facility].owner);
  return directsCompany(p.owner, company, true) ? companies[company].account
         : p.owner == dormOwner                 ? dormAccount
                                                : residents[p.owner].account;
}
void World::fundProject(Id id, Id owner) {
  auto &p = projects.at(id);
  const auto &proposer = residents.at(owner);
  if (p.owner != owner || !proposer.alive || !proposer.present ||
      p.state != ProjectState::AwaitingConsent || p.consented != p.affected)
    throw std::runtime_error("All affected occupants must consent");
  if (!projectNoticeCurrent(id))
    throw std::runtime_error("build.notice_changed");
  const auto &facility = facilities[p.facility];
  if (owner != dormOwner && facility.owner != proposer.account &&
      !directsCompany(owner, companyForAccount(facility.owner), true))
    throw std::runtime_error("structure.error.permission");
  if (activeFires.contains(p.facility))
    throw std::runtime_error("Construction must wait until the fire and smoke are cleared");
  if (p.noticedLease != none) {
    const auto &lease = workspaceLeases[p.noticedLease];
    if (!p.leaseAccepted || !directsCompany(p.leaseRepresentative, lease.company, true))
      throw std::runtime_error("build.lease_consent_required");
    if ((time - lease.nextDue) / 86400 > 1000000)
      throw std::runtime_error("Workspace accounting horizon exceeded");
  }
  if (storageFacilityBusy(p.facility))
    throw std::runtime_error("build.locker_clearance");
  if (p.demolition && std::any_of(orders.begin(), orders.end(), [&](const Order &order) {
        return order.shop == p.facility && order.state == OrderState::ToCustomer;
      }))
    throw std::runtime_error("build.delivery_clearance");
  if (p.requiresMaterials() && (p.source == none || facilities[p.source].demolished))
    throw std::runtime_error("structure.error.workshop");
  Id from = projectPayer(id);
  Id title = facility.owner;
  bool purchaseTitle = p.demolition && p.noticedTitle != none && title != from;
  if (purchaseTitle) {
    bool representedTitle = companyForAccount(title) != none ||
                            std::any_of(residents.begin(), residents.end(), [&](const Resident &r) {
                              return r.account == title;
                            });
    if (representedTitle && !controlsConstructionFunds(owner, title) &&
        std::none_of(p.consented.begin(), p.consented.end(), [&](Id resident) {
          return controlsConstructionFunds(resident, title);
        }))
      throw std::runtime_error("structure.error.permission");
  }
  pay(from, p.escrow, p.budget + p.compensation + p.ownerBuyout + p.leaseOffer,
      "construction-budget");
  p.payer = from;
  for (Id r : p.affected)
    pay(p.escrow, residents[r].account, p.offer, "renovation-compensation");
  if (p.noticedLease != none) {
    const auto &lease = workspaceLeases[p.noticedLease];
    settleWorkspaceLease(lease.id);
    closeWorkspaceLease(lease.id);
    pay(p.escrow, companies[lease.company].account, p.leaseOffer, "workspace-displacement");
  }
  pay(p.escrow, title, p.ownerBuyout, "facility-displacement-buyout");
  p.state = ProjectState::Funded;
  if (p.demolition) {
    auto &f = facilities[p.facility];
    if (purchaseTitle) {
      if (f.kind == FacilityKind::Locker)
        for (auto &lease : storageLeases)
          if (lease.facility == f.id && lease.released && lease.arrears > 0 &&
              lease.arrearsPayee == none)
            lease.arrearsPayee = title;
      f.owner = from;
      f.manager = owner;
      f.askingPrice = 0;
      workspaceOffers.erase(f.id);
    }
    p.openBeforeDemolition = f.open;
    f.open = false;
    for (Id who : f.employees) {
      auto &employee = residents[who];
      if (employee.routine.workSince >= 0)
        clockOut(who);
      if (employee.task == TaskKind::Work && employee.target == f.id)
        stopWalking(who);
      recordPlanChange(who, PlanChange::Closed, f.id);
    }
    auto waiting = f.queue;
    for (auto &s : f.serving)
      waiting.push_back(s.resident);
    for (Id who : waiting) {
      if (residents[who].automatic && who != player)
        redirectService(who, f.id, PlanChange::Closed);
      else {
        leaveQueue(who);
        recordPlanChange(who, PlanChange::Closed, f.id);
      }
    }
    for (const auto &order : orders)
      if (order.shop == f.id &&
          (order.state == OrderState::Waiting || order.state == OrderState::ToPickup))
        cancelOrder(order.id, order.buyer);
  }
  log("construction.funded", owner, id);
}
void World::assignBuilder(Id id, Id worker) {
  auto &p = projects.at(id);
  auto &r = residents.at(worker);
  if (p.state != ProjectState::Funded || p.worker != none || r.role != Role::Builder ||
      builderCommitted(worker) || !r.alive || !r.present)
    throw std::runtime_error("Builder unavailable");
  if (r.carrying != none)
    throw std::runtime_error("Put down the current parcel before accepting construction");
  p.worker = worker;
  p.state = ProjectState::Working;
  try {
    walkToProject(worker, id);
  } catch (const std::runtime_error &) {
    p.worker = none;
    p.state = ProjectState::Funded;
    throw;
  }
}
void World::walkToProject(Id worker, Id id) {
  const auto &p = projects.at(id);
  if (p.worker != worker || p.state != ProjectState::Working)
    throw std::runtime_error("structure.error.permission");
  if (p.materialItem != none && !usableConstructionMaterials(p.materialItem))
    throw std::runtime_error("structure.error.replacement_materials");
  Vec3 destination = projectWorkDestination(id);
  if (p.supplied()) {
    travel(worker, destination, TaskKind::Work, p.facility);
  } else if (p.materialItem != none && items[p.materialItem].carrier == worker) {
    travel(worker, destination, TaskKind::ConstructionDrop, p.id);
  } else {
    travel(worker, destination, TaskKind::ConstructionPickup, p.id);
  }
}
Vec3 World::projectWorkDestination(Id id) const {
  const auto &p = projects.at(id);
  if (p.supplied())
    return facilities[p.facility].pos;
  if (p.materialItem == none)
    return facilities[p.source].pos + Vec3{0, 0, 1.6f};
  const auto &item = items[p.materialItem];
  if (p.worker != none && item.carrier == p.worker)
    return facilities[p.facility].pos + Vec3{0, 0, 1.6f};
  return item.pos;
}
const char *World::facilityDemolitionHold(Id id) const {
  const auto &p = projects.at(id);
  if (!p.demolition || (p.state != ProjectState::Funded && p.state != ProjectState::Working))
    return nullptr;
  const auto &f = facilities[p.facility];
  if (!f.queue.empty() || !f.serving.empty())
    return "structure.error.clearance";
  try {
    checkPlotContents(facilityPlot(f.pos), p.materialItem);
  } catch (const std::runtime_error &) {
    return "structure.error.contents";
  }
  return nullptr;
}
void World::workProject(Id id, double seconds) {
  auto &p = projects.at(id);
  if (p.state != ProjectState::Working || p.worker == none || !std::isfinite(seconds) ||
      seconds <= 0 || seconds > 3600)
    return;
  auto &r = residents[p.worker];
  if (p.materialItem != none && !usableConstructionMaterials(p.materialItem)) {
    p.workAt = -1;
    p.blocked = "structure.error.replacement_materials";
    return;
  }
  if (const char *hold = facilityDemolitionHold(id)) {
    p.workAt = -1;
    p.blocked = hold;
    return;
  }
  if (p.demolition)
    p.blocked.clear();
  if (!canAttendConstruction(r.id, Role::Builder) || r.activity != Activity::Working ||
      !near(r.id, facilities[p.facility].pos) || !p.supplied()) {
    p.workAt = -1;
    return;
  }
  if (p.workAt < 0) {
    p.workAt = time;
    return;
  }
  seconds = std::min(seconds, std::max(0.0, time - p.workAt));
  p.workAt = time;
  double worked = std::min(seconds, p.remaining);
  Money cost = Money(std::ceil(worked / 3600 * r.hourlyWage));
  if (accounts[p.escrow].balance < cost)
    return;
  pay(p.escrow, r.account, cost, "construction-wages");
  p.spent += cost;
  p.remaining -= worked;
  if (p.remaining <= 0) {
    auto &f = facilities[p.facility];
    if (p.demolition)
      changeOfficeEmployer(f.id, f.owner, true);
    if (p.newConstruction) {
      try {
        checkFacilityPlacement(f.floor, f.pos, p.id);
      } catch (const std::runtime_error &error) {
        p.blocked = error.what();
        return;
      }
    }
    p.blocked.clear();
    f.open = !p.demolition;
    f.demolished = p.demolition;
    if (!p.demolition && !p.newConstruction) {
      ++f.stations;
      f.stock += 100;
    }
    p.state = ProjectState::Completed;
    r.activity = Activity::Idle;
    r.task = TaskKind::None;
    r.target = none;
    if (p.materialItem != none) {
      items[p.materialItem].consumed = true;
      items[p.materialItem].reservedAt = none;
    }
    if (p.newConstruction)
      pay(p.escrow, p.contractor, accounts[p.escrow].balance, "construction-company-profit");
    else
      pay(p.escrow, projectPayer(p.id), accounts[p.escrow].balance, "construction-unspent-budget");
    if (f.open && f.kind == FacilityKind::Parking)
      generateParkingBays(f.id);
    if (f.open && f.kind == FacilityKind::Elevator)
      generateLifts();
    if (f.open && f.kind == FacilityKind::Infirmary)
      generateMedical();
    invalidateGeometry(f.floor);
    repriceHousing();
    log("construction.completed", r.id, id);
  }
}
} // namespace mega
