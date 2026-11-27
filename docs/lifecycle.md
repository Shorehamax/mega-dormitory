# Families and lifecycle

M03.1 activates browser family and pregnancy records in the native simulation. It is a development checkpoint within M03, not completion of dependent care or the release gate.

## Clocks and identities

Every resident has a saved birth timestamp and persistent parent and partner IDs. One game year is 365 game days. The lifecycle controller checks hourly and schedules an earlier event for a due birth. Birth and ageing use game time, independent of real-time playback speed. Age six permits the existing schooling routine; adulthood permits ordinary careers; automatic employees retire at seventy after current physical commitments finish. Earned wage claims remain payable. A manually controlled elder may explicitly choose continued work. Old age above eighty-five adds health pressure through the normal needs system.

Partnerships require nearby, awake adults, mutual trust, compatible choices and line of sight. Automatic residents can form a pair after at least three real conversations. A manually controlled recipient must accept a proposal. Close relatives cannot partner. Separation clears the reciprocal partnership, retaining each child's permanent parent identities.

Both partners must choose future children before conception. A living healthy female resident aged twenty through forty-two and a living adult male partner must actually meet. Eligible attempts have a personal daily cooldown, with probability 0.0007 multiplied by the fertility rule. The controller checks availability hourly so normal night sleep does not permanently prevent daytime attempts. Gestation lasts 280 game days. Turning future children off does not erase an existing pregnancy; the father is captured at conception and survives later separation or death.

## Birth and resources

A birth adds one permanent resident, zero-balance account, personality, interests and English/French/Chinese name forms. It extends actor, name and residence indexes safely. No money, clothes, purchased items, tenancy or property are created as a reward for birth. Placement requires real supported space away from existing bodies. A climbing, airborne or transported mother, an obstructed location or the 500,000-resident limit delays delivery. The original due date remains recorded; quiet hourly retries and the family submenu explain the wait.

The newborn's actual hunger, thirst, hygiene and health continue through ordinary needs. This checkpoint does **not** claim complete automatic newborn housing, caregiving, school funding or guardianship. Those connecting behaviors belong to M03.2–M03.4. The existing M02 household-support system remains available to agreed household members; parentage alone does not authorize taking anybody's wallet, belongings or bed. The browser's same-floor magical food/water transfer is not used.

## Controls

Open **Menu → My life → Household & decisions → Family & lifecycle**. Inspect age, partner, parents, due date and delayed-birth retry time. Nearby trusted adult contacts can receive a partnership proposal; a pending proposal can be accepted. End a partnership or change willingness for future children here. Private controls apply to the player or a Cheat-controlled resident. New-game settings and Cheat settings expose the fertility multiplier; zero prevents new conceptions while existing pregnancies continue.

## Compatibility

Browser imports activate exact birth times, parents, reciprocal partnerships, pregnancy deadlines, fertility and historical birth/partnership totals. Previously imported native saves activate their archived records once, including worlds that later gained native immigrants. Older native worlds without family data retain their current ages and gain no invented relatives or pregnancy. Historical parent IDs remain valid after death or emigration. Active maternal pregnancy ends on death or departure from the simulated dormitory.

Archives remain preserved for audit. Loading a native save does not replay prior births or historical account transfers. The bounded parser rejects malformed relatives, cyclic ancestry, invalid clocks, partial explicit lifecycle maps and unsupported settings.

## Verification

See [lifecycle verification](evidence/lifecycle-verification.json). The connected rendered replay is `--playtest-family-lifecycle`; it uses an explicitly seeded near-term pregnancy to exercise the normal event scheduler, consenting partnership, birth, family panels and native save/reload. It does not claim 280 days of unattended infant care.
