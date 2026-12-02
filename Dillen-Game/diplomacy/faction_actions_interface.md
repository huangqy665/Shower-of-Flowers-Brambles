# Faction actions: integration contract

The public program namespace is `dillen.diplomacy.faction`. The native source is
`native/faction_actions.txt`, bound by `native/faction_actions.dsource`
(`game.diplomacy.faction_actions`, importing `game.diplomacy.pact_commands` and its
ordinary-offer operators). No shared responder, player header or localisation change is required by the content.

## Player ABI

Subject is the session-authorized player country, never the country currently under the mouse.
List via `rows` with **only** `recipient: dillen.country`; its predicates are the six row IDs below.
This is deliberately not the execution predicate: for example, a nonmember may see Start Align
towards a country which leads no faction. Show the row disabled if the required execution roles cannot be bound.
For a command, check its `trigger`, freeze subject and roles, execute its default entry.
Do not swap direction or substitute a new membership or pact on confirmation.

| Row / execution ID | Roles in declaration order | Faction owner | Original title / ordinary tooltip / confirmation |
|---|---|---|---|
| `invite_faction` | recipient, faction | player | INVITEFACTIONTITLE / INVITEFACTIONDESC / INVITEFACTIONNEWDESC |
| `join_faction` | recipient, faction | recipient | JOINFACTIONTITLE / JOINFACTIONDESC / JOINFACTIONNEWDESC |
| `start_align` | recipient, faction | recipient | ALIGNTITLE / ALIGNDESC / ALIGNNEWDESC |
| `stop_align` | recipient, faction, pact | recipient | STOPALIGNTITLE / ALIGNDESC / STOPALIGNNEWDESC |
| `start_influence` | recipient, faction | player | INFLTITLE / INFLDESC / INFLNEWDESC |
| `stop_influence` | recipient, faction, pact | player | STOPINFLTITLE / STOPNFLDESC / STOPINFLNEWDESC |

- Bind `faction: dillen.faction` to the owner's **unique** outgoing `dillen.country.in_faction`.
  Bind `pact: dillen.diplomacy.faction_pact` to the unique unended record of kind `align` or
  `influence` with the frozen actor, recipient and faction endpoints. Missing/ambiguous is not a row key.
- Both proposals create a normal `dillen.diplomacy.offer`, with the unchanged sender/recipient relations,
  kind equal to the program ID, and one outgoing `dillen.diplomacy.offered_faction`. Nothing joins on send.
  Bind **these two kinds only** to `dillen.diplomacy.faction::respond` (not `dillen.diplomacy.offer::respond`):
  subject = addressed player, role = `offer: dillen.diplomacy.offer`, reject = `trigger` + option `reject`,
  accept = `can_accept` + option `accept`. The sender, joiner and faction come from that receipt.
  Both use the common 96-hour reply clock and ordinary expiry; a stale positive reply cannot close the receipt.
- Incoming descriptions: `INVITEFACTIONREQDESC` / `ASKFACTIONREQDESC` (`ACTOR`, `FACTION`).
  Invite confirmation uses `COUNTRY`, `FACTION`; join uses `FACTION`. Original `DIP_INFLUENCECOST` line
  displays **alliance** prices (1.00 invite / 5.00 join); the frozen **faction** fees actually payable on
  acceptance are both 0. Align/influence starts use `RECIPIENT`, `FACTION`, the static modifier's
  `align_towards` for `VAL`, and `UNLIMITED` for `TIME` in this data. Stops use `RECIPIENT`.
  The original tooltip spellings above are intentional. No prediction or invented message is needed.
- List/button: original `country_diplomacy.diploaction_list` / `diploactionentry.button_diploaction`,
  sprite `GFX_small_listbutton_1`. Invite/join follows access, then align; influence belongs in the
  at-peace group. See local `CDiplomacyActions.cs` and `CFactionText.cs`; no new GUI/GFX is supplied.

## Root and simulation hooks

Lock these 13 program identities under the namespace: `country`, `rows`, `admission`,
`invite_faction`, `join_faction`, `start_align`, `stop_align`, `start_influence`, `stop_influence`,
`respond`, `inherited_wars`, `pair_war_set`, `pacts_daily`. Non-player identities:

| Program | Subject; roles | Use |
|---|---|---|
| `country` | country; none | Pure `leads`, `unaffiliated`, `major` |
| `admission` | joiner; recipient = owner, faction | Pure `valid`, `selectable` (joiner gates), `settleable` (not the send-time distance/neutrality/fee/diplomat test) |
| `inherited_wars` | entrant; recipient = leader, sender = principal joiner | Pure `known`, checks representability of the actual side changes |
| `pair_war_set` | one country; recipient = the other | Internal default entry: end both directions of influence, not alignment. Call after the sides are joined or **before** removing an opposing endpoint. Trigger requires actual opposition, not just two country IDs. `inheritance_known` is a separate pure predicate. |
| `pacts_daily` | paying country; none | Call at the head of each country's diplomacy day **when `trigger` matches**. Date guard prevents a second charge on same-day retry/load. Not a GUI or per-frame action. |

The faction responder already runs the pair-war hook for inherited wars. Other war start/peace/leave
writers need the hook at their own mutation boundary. Keep the existing ordinary-offer expiry schedule.
No additional startup or load-time reconstruction is needed.

- Attach component `dillen.diplomacy.faction_seat` v1 on every country, generation 0 initially.
  Among actual members the least generation leads; ties use the real `dillen.country.registry_position.position`.
  New seats follow existing ones; the joiner precedes its direct subjects, whose common generation preserves
  registry order. An earlier country whose membership is unproved prevents a leadership claim. Never select the
  smallest entity ID. Future runtime join/promotion writers must maintain seat order.
- Keep the new non-initial template `dillen.diplomacy.faction_pact.runtime`, entity type
  `dillen.diplomacy.faction_pact`, component `dillen.diplomacy.faction_pact_state` v1. It stores
  kind, global creation ordinal, start/end units (-1 end means running), and the **typed**
  `dillen.topbar.modifier` definition selected by the ideology group's `faction.influence`.
- Lock the six v1 relations under `dillen.diplomacy.`: `faction_pact_actor`, `faction_pact_recipient`,
  `faction_pact_faction` (pact → respective endpoint), `faction_modifier` (beneficiary → active pact),
  `offered_faction` (offer → frozen faction), `admitted_country` (accepted offer → countries newly moved).
  Stop, expiry and insolvency remove the modifier edge, **not** the dated pact record. The beneficiary is
  the aligner on Align and the recipient on Influence. Do not put a topbar static definition into the
  shared modifier-input map typed for `dillen.event_modifier.definition`.

Files: `contracts/components/faction_seat.dcomponent`, `contracts/components/faction_pact.dcomponent`,
`native/entities/faction_pact.dentity`, and `contracts/relations/schemas/<relation suffix>.drelation`
for the six IDs above. Membership, war roles, registry order, stockpiles, ordinary receipt and clock
are existing contracts, not parallel copies.

Default-entry operators: `issue_membership_offer` for invite/join; `make_pact`, inherited
`spend_influence`, `stamp_direct_diplomat` for starts; `stop_selected_pact`, `stamp_direct_diplomat`
for stops. Reply choice operators are `admit_letter` / `decline_letter`. Internal mutations use
`enter_camp`, `inherit_leader_wars`, `end_bound_pact`, `end_pair_influences`, `maintain_faction_pacts`.
These are authoring operators, **not** independent player commands.

## Evidence and limits

- Local `COfferRules`, `CFactionOffers`, `CFactionMembership`, `CFactions` and `CWarSides`:
  acceptance rechecks the frozen leader/faction, absence of exile/membership and war with a member;
  it does **not** charge a sending fee or retest triangle distance. It moves the joiner and direct
  puppets, removes the joiner's alliances with faction members in both directions, and invokes the
  existing native war-side program where required. Limited attacking wars are excluded; defending
  wars are not. A puppet follows only a war its overlord participates in, including the joiner's
  entrance in the same settlement. Each new enemy costs 100 standing from the entrant's direction,
  clamped to -200 and mirrored without copying the diplomat clock. No hit for a pre-existing participant.
  If that standing is unknown/ambiguous, or an active bilateral trade would need an unavailable
  cancellation writer, acceptance fails closed rather than skipping a war, inventing zero, or granting partial membership.
- `CPacts`, `CPactPasses`, `COfferCommand`, local defines: alignment start spends 1, its stop must
  afford 1 but pays nothing; influence start spends 3, stop pays nothing. Every proposal or direct
  issue sends the actor's diplomat for 168 hours inclusive. A direct command stamps a **busy** channel
  at the real clock, never a cleared channel. Influence costs 1 daily per surviving pact in creation order;
  the first unaffordable one consumes the remainder and ends, as do later unaffordable ones. Align has no upkeep.
  The local duration defines are both -1. Daily pair expiry uses the source's two owning-country outer gates.
- `CAlignment.Squared` / `CFactions.Within`: strict squared distance to the **group corner**, never the leader's
  marker. The semantic numeric getter is type-strict. Inside the 50-unit bounding box (numeric comparison),
  probing the bounded whole-number coordinates identifies an Integer leaf without trying a Decimal getter
  on it. Only the remaining Decimal leaf is read as Decimal. Computation uses frozen hundredths and floors
  each squared term to original thousandths. Missing coordinates do not become (0,0). **No parser patch needed.**
- Missing effective-neutrality/threat producer: known nonnegative base neutrality ≤25 is a sufficient proof
  for sending; higher/unknown base is not an assertion of refusal in the original. No invented threat.
  The pact and active typed modifier are real input to `CAlignment.InfluenceTerm`; a full seven-term daily
  triangle producer and its effective neutralities are not present here. No partial movement, forecast, or
  forced teleport is written. The faction AI scorer (including land safety and country overrides), automatic
  AI replies, original message/sound dispatch, the leadership slider's live upkeep forecast, and adjacent
  law/AI/mobilisation/allied-objective refreshes
  outside the existing war-side command are not implemented. No fictitious acceptance probability or zero score.

## Verification

Run `python -B Project-Dillen/tests/faction_actions_source_probe.py -v` from the workspace root: source-only
ABI, field/role references, local defines, coordinate variants/boundary, seat order, frozen stop, reply
orientation, limited/defensive/overlord war cases and oldest-first upkeep. This reads the actual authored
blocks, including the shared recipient/96-hour predicate; it is not the native compiler, game, or a save/load run.

Official-build checks: save pending invite/join, change selection, reload and accept the original ID once;
switch the owner's faction and verify only rejection remains. At hours 96/97 and dispatch hours 168/169
test inclusive cutoffs. Test wartime settlement with and without a known standing, direct-puppet inheritance,
no unintended alliance cleanup, and rollback on a failing final obligation. Start align/influence towards
the same beneficiary and camp, confirm shared exclusion, stop/restart, then submit the **old** stop. Advance
one diplomacy day with funds for just one of two influences; reload and repeat that day, checking actual
stockpiles, modifier edges and end timestamps. None of these runtime checks has been run here.
