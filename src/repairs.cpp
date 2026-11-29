#include "mega/world.hpp"
#include <algorithm>
namespace mega {
ConstructionQuote World::surveyRepair(Id actor, Id fid) const {
  const auto &f = facilities.at(fid);
  const auto &r = residents.at(actor);
  if (!r.alive || !r.present || activeFires.contains(fid) || !f.open || f.condition >= .99f ||
      !(f.manager == actor || operatingAccount(fid) == r.account ||
        directsCompany(actor, companyForAccount(operatingAccount(fid))) ||
        (actor == dormOwner && f.owner == dormAccount)))
    throw std::runtime_error("repair.error.survey");
  if (std::any_of(repairs.begin(), repairs.end(),
                  [&](const Repair &p) { return p.facility == fid && !p.complete; }))
    throw std::runtime_error("structure.error.busy");
  Id workshop = nearestAt(f.pos, FacilityKind::Workshop);
  if (workshop == none)
    throw std::runtime_error("structure.error.workshop");
  const Repair terms;
  return {operatingAccount(fid), workshop, terms.budget, 0, 1, terms.remaining, f.pos};
}
Id World::requestRepair(Id actor, Id fid, const ConstructionQuote *expected) {
  const auto quote = surveyRepair(actor, fid);
  checkConstructionFunding(quote, expected);
  Repair p;
  p.id = Id(repairs.size());
  p.facility = fid;
  p.workshop = quote.workshop;
  p.budget = quote.budget;
  p.payer = quote.payer;
  p.spent = 0;
  p.remaining = quote.work;
  p.escrow = account("Maintenance contract");
  pay(quote.payer, p.escrow, p.budget, "repair-escrow");
  repairs.push_back(p);
  return p.id;
}
void World::assignRepair(Id worker, Id id) {
  auto &r = residents.at(worker);
  auto &p = repairs.at(id);
  if (p.partItem != none && !usableConstructionMaterials(p.partItem))
    throw std::runtime_error("structure.error.replacement_materials");
  if (!r.alive || !r.present || r.role != Role::Repairer || !onShift(worker) || p.worker != none ||
      p.complete || r.carrying != none)
    throw std::runtime_error("Repair worker unavailable");
  for (auto &other : repairs)
    if (other.worker == worker && !other.complete)
      throw std::runtime_error("Finish the current repair contract first");
  clockOut(worker);
  p.worker = worker;
  p.workedAt = -1;
  try {
    travel(worker, repairDestination(id), TaskKind::None, none);
  } catch (const std::runtime_error &) {
    p.worker = none;
    throw;
  }
}
Vec3 World::repairDestination(Id id) const {
  const auto &p = repairs.at(id);
  if (!p.parts)
    return facilities[p.workshop].pos;
  const auto &part = items[p.partItem];
  if (p.worker == none || part.carrier != p.worker)
    return part.pos;
  return facilities[constructionTool(p.worker) == none ? p.workshop : p.facility].pos;
}
void World::beginRepairWork(Id worker, Id id) {
  const auto &p = repairs.at(id);
  auto &r = residents.at(worker);
  if (p.partItem != none && !usableConstructionMaterials(p.partItem))
    throw std::runtime_error("structure.error.replacement_materials");
  if (p.complete || p.worker != worker || !canAttendConstruction(worker, Role::Repairer) ||
      !near(worker, repairDestination(id), 3))
    throw std::runtime_error("structure.error.attend");
  r.activity = Activity::Working;
}
void World::repairTick() {
  for (auto &p : repairs)
    if (!p.complete && p.worker != none) {
      auto &r = residents[p.worker];
      if (!r.alive || !r.present || r.role != Role::Repairer) {
        if (p.partItem != none && items[p.partItem].carrier == r.id) {
          items[p.partItem].pos = position(r.id);
          items[p.partItem].carrier = none;
          r.carrying = none;
        }
        p.worker = none;
        p.workedAt = -1;
        continue;
      }
      if (!canAttendConstruction(r.id, Role::Repairer)) {
        p.workedAt = -1;
        continue;
      }
      if (p.partItem != none && !usableConstructionMaterials(p.partItem)) {
        p.workedAt = -1;
        continue;
      }
      if (!p.parts) {
        if (!near(r.id, facilities[p.workshop].pos, 3))
          continue;
        if (accounts[p.escrow].balance < Repair::partsPrice + Repair::completionWage)
          continue;
        Id payer = p.payer == none ? operatingAccount(p.facility) : p.payer;
        p.partItem = buyConstructionMaterials(r.id, p.workshop, payer,
                                              p.escrow, p.facility, 1, Repair::partsPrice,
                                              "repair-parts-and-tools");
        if (p.partItem == none)
          continue;
        p.spent = p.supplySpent() + Repair::partsPrice;
        if (constructionTool(r.id) == none) {
          Item tool;
          tool.id = Id(items.size());
          tool.kind = ItemKind::Tools;
          tool.owner = r.account;
          tool.carrier = r.id;
          tool.pos = position(r.id);
          items.push_back(tool);
          r.items.push_back(tool.id);
        }
        p.parts = true;
        travel(r.id, repairDestination(p.id), TaskKind::None, none);
        continue;
      }
      auto &part = items[p.partItem];
      if (part.carrier != r.id) {
        if (!recoverConstructionMaterials(r.id, p.partItem))
          continue;
        travel(r.id, repairDestination(p.id), TaskKind::None, none);
        continue;
      }
      if (constructionTool(r.id) == none) {
        p.workedAt = -1;
        if (r.activity == Activity::Working &&
            accounts[p.escrow].balance >= Repair::completionWage + workshopToolPrice &&
            buyWorkshopTool(r.id, p.workshop, p.escrow)) {
          p.spent = p.supplySpent() + workshopToolPrice;
          travel(r.id, repairDestination(p.id), TaskKind::None, none);
        }
        continue;
      }
      if (!near(r.id, facilities[p.facility].pos, 3) || r.activity != Activity::Working ||
          part.consumed || r.carrying != p.partItem ||
          accounts[p.escrow].balance < Repair::completionWage) {
        p.workedAt = -1;
        continue;
      }
      if (p.workedAt < 0) {
        p.workedAt = time;
        continue;
      }
      p.remaining -= std::min(60.0, std::max(0.0, time - p.workedAt));
      p.workedAt = time;
      if (p.remaining <= 0) {
        p.remaining = 0;
        p.complete = true;
        part.consumed = true;
        part.carrier = none;
        part.reservedAt = none;
        r.carrying = none;
        facilities[p.facility].condition = 1;
        pay(p.escrow, r.account, Repair::completionWage, "repair-completed-wage");
        pay(p.escrow, facilities[p.workshop].owner, accounts[p.escrow].balance,
            "repair-company-profit");
        r.activity = Activity::Idle;
        log("repair.completed", r.id, p.facility);
        serve(p.facility);
      }
    }
}
} // namespace mega
