# MiniWorld

![A spring morning in the city of Stormmoor](docs/overland.png)

A tiny, persistent pixel-art island for the **ESP32-2432S028 "Cheap Yellow Display"**.
Tribes live, farm, trade, fall ill, split apart and grow from camps into cities, whether you watch or not.
You mostly observe, but there are a few god powers.

## Quick start

1. Install [PlatformIO](https://platformio.org/install) (the VS Code extension, or `pip install platformio`).
2. Plug the CYD in over USB and flash it from this folder:
   ```bash
   pio run -e cyd -t upload
   ```
   (PlatformIO finds the port itself; add `--upload-port COM3` if you have several boards.)
3. On first boot, tap the four crosses to calibrate the touch screen. A new island is generated and starts living.
4. Leave it running. After a minute without touches, the camera tours the island by itself.
   **Tap** a villager to follow them, **drag** to look around, **long-press** to zoom, and tap the **☰ tab**
   (top right) for the menu: island map, tribes, chronicle, god powers and settings.

The island saves itself every 5 minutes and carries on after a power cut. The rest of this page explains how it all
works, when you want to know.

| The whole island | A tribe up close |
|---|---|
| ![Island map: four cities, a camp and an outlaw band](docs/island-map.png) | ![Tribe page: leader, faith, stocks, crime, research, discoveries and members](docs/tribe-detail.png) |
| **The chronicle** | **The island's history** |
| ![Chronicle: duels, a trial by combat, wolves, festivals, a fine catch](docs/chronicle.png) | ![History: six years of population per town, and the milestones](docs/history.png) |

## The world

- **Island**: 96×96 tiles, procedurally generated. It has beaches, meadows with berry bushes, deciduous and pine
  forests, rocky hills and mountain ranges. Seasons recolour everything, and in winter it snows.
- **Time**: 1 day = 3 min, 1 season = 12 days (36 min), 1 year = 48 days (2.4 h) at x1 speed. Crops take about a
  week to ripen (two in autumn), buildings take days of work, discoveries take a long time, and people age two
  years per island year, so a child takes about 6 island years (14 h at x1) to grow up. The early camps and hamlets
  get plenty of time before villages, towns and cities appear. Villagers wake at dawn,
  work and haul goods, walk home at dusk and sleep. At night the windows glow.
- **Villagers** have names, ages, jobs and needs: farmer, woodcutter, miner, fisher, hunter, gatherer, builder
  and trader, plus the specialists that discoveries and buildings unlock (doctor, surgeon, teacher, priest, herder,
  smith, soldier, scholar, guard, jailor, miller, baker, brewer, innkeeper, forester). Children play and help pick berries, and elders tell stories, which adds
  knowledge. Paths wear into the grass where people walk, so roads form on their own. Each villager has a purse
  of personal wealth and, for some, a criminal record. Up to 400 people (a town grows to 80 by births) and 72
  animals.
- **Tribes** manage food, wood, stone, pelts and gold. They assign jobs, place and build tents, huts, stone houses,
  storehouses, wells, workshops, markets, temples, towers, barracks, libraries, bathhouses, jails, dungeons and
  guardhouses, and advance through the eras **Camp → Hamlet → Village → Town → City**. A tribe holds at most 80
  people. Up to 6 settlements and 2 outlaw bands share the island.
- **Personalities**: every adult has two of 26 traits (never both halves of an opposing pair). Children are born
  with one and grow into the second when they come of age at 12 (see *Upbringing* below). Each tribe gives jobs to whoever is most *talented* for them. Talent also sets work speed, and the
  follow panel says when someone is "a born Priest".

  | Trait | Talent for | Behaviour |
  |---|---|---|
  | Nurturing | doctor, priest, teacher | pupils learn faster; lifts tribe happiness; talks down brawls |
  | Sly | trader, priest | better deals; sometimes caught cheating (relations drop) |
  | Strong | woodcutter, miner, smith | carries more, builds faster |
  | Curious | teacher, gatherer | learns fast at school; adds knowledge |
  | Pious | priest | raises devotion |
  | Brave | hunter, surgeon | catches prey from further off; survives raids; makes raids deadlier for attackers |
  | Lazy | fisher | sleeps in, quits early, naps under trees |
  | Diligent | farmer, builder | up early, works late and faster |
  | Greedy | trader | steals food from the stores |
  | Quarrelsome | hunter | picks fights; volunteers for raids; brawls sour relations between tribes |
  | Charming | trader, priest | likely to lead; trades warm relations |
  | Clever | doctor, surgeon, smith | adds knowledge |
  | Hardy | miner, fisher | rarely sick, lives longer |
  | Sickly | — | sickens easily |
  | Restless | trader, hunter | first to join an exodus; moves to friendly tribes |
  | Green-thumbed | farmer, herder | bigger harvests |
  | Reckless | woodcutter, hunter | works fast, has accidents (sometimes fatal); eager raider |
  | Calculated | surgeon, trader, miner | good deals, rarely caught; adds knowledge |
  | Empathic | doctor, priest, teacher | lifts morale; never starts fights; talks fights down |
  | Sociopath | hunter, trader | steals, cheats, lowers morale; a brawl can turn deadly |
  | Optimist | gatherer, priest | lifts morale; recovers from sickness faster |
  | Pessimist | — | lowers morale; first to join an exodus; slower recovery |
  | Patient | fisher, teacher | never starts fights; calms others |
  | Impatient | — | works fast but picks fights |
  | Principled | priest, teacher | never steals or cheats; refuses to raid; warms trade |
  | Devious | trader, priest | steals and cheats |

  The 26 traits form opposing pairs: Lazy/Diligent, Hardy/Sickly, Reckless/Calculated, Empathic/Sociopath,
  Optimist/Pessimist, Patient/Impatient and Principled/Devious. No one has both halves of a pair.

  **Relationships**: every pair of villagers has a *compatibility*. Shared traits draw people together, opposing
  traits push them apart, Charming and Empathic people are easy to like, Quarrelsome people and Sociopaths are
  not, and the Principled can't stand cheats. It drives:
  - **Marriage**: singles pair up with the most compatible partner in their tribe. Couples have the children, and
    happier couples have more. The follow panel shows a heart and the partner's name.
  - **Inheritance**: a newborn's one trait comes from the parents: a trait both share passes on 75% of the time,
    otherwise it is often one parent's, sometimes neither.
  - **Fights**: the quarrelsome pick fights with almost anyone; others only with people they can't stand.
  - **Trade**: a caravan goes better when the trader gets along with the other tribe's chief.
  - **Morale**: a tribe is happier when its people get along with their chief.

  **Upbringing**: the second trait is settled once, the day a child turns 12, by the world they grew up in. Every
  trait is scored, the three likeliest are kept (never the child's own trait or its opposite), and chance picks
  one of those. What counts:
  - **Hard or easy times**: famine, hunger and cold breed the Hardy, Greedy and Pessimist; plenty breeds Optimists,
    the Lazy and the Charming. A varied diet makes the Strong, and a sickly childhood the Sickly.
  - **Standing**: the ruler's children and the well-off grow up Greedy, Charming or Lazy; poor children in a rich
    town turn Sly, Diligent or Restless, and in a crowded city sometimes Devious or Quarrelsome.
  - **The streets**: crime, corruption and infamy raise the Sly, Devious, Quarrelsome and Reckless (a few grow up
    Principled out of spite). A safe, well-guarded town raises the Principled. Danger makes the Brave.
  - **Town and country**: city children grow Impatient, Restless and Sly; village children Green-thumbed and
    Patient. Devotion makes the Pious, a tavern the Charming and the Quarrelsome.
  - **Mentors**: schooling makes the Curious, Clever and Calculated; scholars, priests and doctors leave their mark.
  - **Role models**: the grown-ups at home count most, then the ruler, then the friends they ran with.

  So towns take on a character over the generations. A city that lets crime run raises more rogues, and
  very occasionally one slides into ruin, though the law, the guards and the few who grow up hating it push back.
  The chronicle notes what each ruler's heir grows up to be. In the member list a child shows as `Curious/..`
  until their second trait forms.

  The leader's style (Trader, Builder, Hothead, Healer, Scholar or Pious) comes from their own traits.

  **Families & dynasties**:
  - **Lineage**: every child knows its mother and father. Nobody marries a parent, child or sibling. The follow
    panel shows a child's parents and everyone's family name.
  - **Houses**: a new ruler (from a Hamlet on) founds a noble house; a villager who amasses a great fortune
    founds a merchant house (a few per town). Children take the house of whichever parent's house stands higher;
    a spouse without a house marries into the other's. Two houses joined by a ruler's wedding make the chronicle.
  - **Prestige**: reigns, deeds (killing a bear) and a growing line add honour; a member in jail stains the name.
    Living members and their wealth count too.
  - **Inheritance**: when someone dies, their purse passes to their spouse and children (or to the town).
  - **Succession**: from a Village on, the throne passes down the ruling house: the eldest of its blood takes
    it. If the line has no adult left, the people choose, and a great house's name helps. A hated ruler (happiness
    under 30) can be overthrown by the strongest rival house. Houses with no one left die out.
  - The tribe detail screen shows the ruling house (and how many reigns) and the town's other houses.
- **Castaways**: tribeless strangers in plain clothes wash up on lonely beaches and make the long trek inland to a
  tribe with room. They favour small or struggling tribes, and bring the sex a dying tribe lacks. When the island
  is crowded, only struggling tribes get them.
- **Dying tribes**: a tribe that is dying out (6 or fewer people, or no one of one sex) first looks for a friend:
  a tribe it gets on well with, a kindly Healer or Pious chief, or its own lord. If it finds one, the last of its
  people move there with all their stores ("The last 5 of Windford join Stormmoor"). With no friend, hard folk
  under a hard chief may **turn outlaw** instead. Otherwise, if it still has at least 3 adults, it may raid a
  neighbour to carry off a child. Relations crash.
- **Generations**: people age two years per island year, so children grow up in a few hours. From 6 they go to
  school (if there is one), from 9 they work as apprentices, at 12 they're adults, and from 52 they're elders.
- **Roads**: footpaths wear into the grass on their own (25% faster). With Road building, builders pave busy
  paths into cobbled roads (60% faster). Cobbles work loose over a couple of years (faster in winter and storms):
  a worn road shows dirt patches, loses its speed bonus below 70% condition, and turns back into a dirt track if
  nobody relays it. Builders spend stone keeping roads in repair.
- **Technology**: each tribe researches one discovery at a time, using knowledge from adults, elders, educated
  people, buildings and its own aptitude. Caravans share ideas. **Scholars** (from a Library, or one at a School
  from Village on) push the current research directly. Each scholar loves one field (farming, crafts, lore or
  war), chosen by their personality: Green-thumbed, Patient, Hardy and Optimist minds lean to farming; Clever,
  Diligent, Calculated, Principled, Charming and Greedy ones to crafts; Curious, Pious, Nurturing, Empathic,
  Sickly, Pessimist, Sly and Devious ones to lore and the occult; Brave, Strong, Quarrelsome, Reckless,
  Impatient, Restless and Sociopath ones to war. A scholar studies their own field about twice as well as the rest,
  and a tribe's scholars tilt what it chooses to research next. The follow panel shows what a scholar loves.

  | Discovery | Field | Needs | Unlocks |
  |---|---|---|---|
  | Stonework | crafts | — | Well; miners haul more |
  | Herbalism | lore | — | Clinic + **Doctor** (visits the sick) |
  | Husbandry | farming | — | Pasture + **Herder** (sheep, steady food) |
  | Writing | lore | — | School + **Teacher**, Library + **Scholar** |
  | Masonry | crafts | Stonework | Stone houses, towers |
  | Irrigation | farming | Stonework | Ditches: fields near water yield more and grow through droughts |
  | Boatbuilding | farming | — | Dock and a fishing boat that puts to sea |
  | Theology | lore | Writing | Temple + **Priest** |
  | Currency | crafts | Writing | Market, richer caravans |
  | Smithing | crafts | Masonry | Workshop + **Smith**, Mine (iron or gold) |
  | Medicine | lore | Herbalism + Writing | Hospital + **Surgeon** (pulls the gravely ill through, more births) |
  | Road building | crafts | Masonry | Paved roads |
  | Astronomy | lore | Theology + Writing | Faster research, crops weather droughts |
  | Engineering | crafts | Smithing + Road building | Faster building and repairs; required for a City |
  | Preservation | farming | Husbandry | Stored food spoils half as fast |
  | Tanning | farming | Husbandry | Hides from deer and boar; hunters go out for furs before winter |
  | Crop rotation | farming | Irrigation | Bigger harvests, blight half as likely, planned rotation (kinder to the soil) |
  | Mysticism | lore | Theology | Seers foretell storm years; fewer storm injuries |
  | Alchemy | lore | Mysticism + Herbalism | Elixirs: milder sickness, elders live longer |
  | Occultism | lore | Alchemy + Astronomy | Rites that calm storms: half the damage and injuries |
  | Weaponry | war | Smithing | Barracks + **Soldier** |
  | Tactics | war | Weaponry + Writing | Soldiers die less in raids and defend better |
  | Fortification | war | Tactics + Engineering | Walls: raiders die far more often |
  | Sanitation | crafts | Engineering + Medicine | Bathhouse; less filth |
  | Feudal law | crafts | Currency | Fewer thieves get away; lets a Town or City take **vassals** |
  | Milling | farming | Masonry | Windmill + **Miller**, Bakery + **Baker** (bread) |
  | Brewing | farming | Husbandry | Hops, Brewery and Winery + **Brewer**, Tavern + **Innkeeper**, Dance hall |
  | Aqueducts | crafts | Engineering + Masonry | **Aqueduct**: running water for a City |
  | Plumbing | crafts | Aqueducts + Sanitation | **Sewers** under a City: far less filth and sickness |
  | Drama | lore | Writing + Currency | **Theatre** |

  Orchards need Husbandry, and a Granary needs Stonework. Water towers and the Arena need Engineering, a Brothel
  Currency; a Fight pit needs nothing but a Village.

  The later discoveries are expensive: a big city takes many years to learn them all.

  Eras need people *and* discoveries. Hamlet needs 10 people. Village needs 18 people, 3 discoveries, a store and
  a well. Town needs 28 people, 6 discoveries, a market, a temple or school, and stone houses. City needs 42 people,
  10 discoveries including Engineering, a temple, and 7 stone houses.
- **Leaders**: each tribe has an Elder, Chief or Mayor, depending on its era, who wears a little gold crown. A
  leader with vassals is a Lord or Lady, and the ruler of the island is King or Queen (a taller crown with a red
  jewel). The chief's trait steers the tribe:
  - *Trader*: more caravans, warmer relations.
  - *Builder*: builds ahead of need and faster.
  - *Hothead*: raids sooner, drives outcasts away.
  - *Healer*: sickness is milder.
  - *Scholar*: researches faster.
  - *Pious*: more devotion, more priests.

  When a leader dies, someone new takes over, and the chronicle records it.
- **Religion**: every tribe worships a spirit (Sun, Sea, Forest, Storm, Moon or Earth). Devout tribes with priests
  send *you* extra faith. Your blessings raise devotion, and lightning and plague shake it. Each spirit has a yearly
  holy-day festival. Devout tribes can convert their friends, and a shared faith warms relations.
  - **Devotion** drifts toward a level the town earns: about 30% with nothing, more with priests, a temple, a
    cathedral, a pious ruler, pious townsfolk, hard times and holding the spirit's holy site. Comfort cools it: a
    great city, a brothel and a crooked clergy.
  - **The church** collects a tithe from the treasury (more in a big, devout town). It pays for the holy-day
    festival, feeds the hungry in a famine, and in a devout city rebuilds the temple as a **cathedral** (500 of its
    own gold). Each cathedral on the island raises your faith limit by 5 (up to 40). A rich church (over 1,000
    gold) spends a little every day on alms and good works.
  - **The clergy's sway** grows with devotion, priests, a cathedral and a full church purse. Strong priests under a
    ruler who isn't pious lead to strife. In time the ruler bows to the priests (and rules as a Pious leader),
    seizes the temple's gold, or, when the priests are strong enough, is deposed in favour of a pious successor.
  - **Zeal**: a very devout town with powerful priests closes its brothel, sours on towns of other faiths and may
    declare a **holy war** on a town of another faith that holds its spirit's holy site. Its soldiers march until
    that town bends the knee (and may be made to convert), or the war peters out after two years.
  - **Holy sites**: each spirit has one on the island: the Sun Stone on an open hilltop, the Sea Shrine on the shore,
    the Elder Tree deep in the woods, the Storm Peak in the mountains, the Moon Pool by a still lake and the Deep
    Cave under the mountains. No one builds on them or fells the Elder Tree. The town whose lands hold a site gains
    devotion and the pilgrims' coin. The island map marks them with a gold cross.
  - **Pilgrims**: a few times a year (most in the spirit's holy season, never in winter), a handful of the faithful
    walk with staffs to their spirit's site, leave an offering, pray and walk home. Bandits rob them, and a zealous
    town of another faith jeers them off its holy ground.
  - **Holy orders**: a devout city with a cathedral founds an order (250 of the church's gold), whose **monastery**
    stands out past the houses. Two to five **monks** in brown hoods live by its rule. Every monastery brews ale,
    raises devotion and holds part of the church's silver, which raiders and bandits may carry off. What the monks
    do follows the town's spirit:

    | Spirit | Order | The monks |
    |---|---|---|
    | Sun | Dawn Brothers | nurse the sick like doctors, and blunt a great plague |
    | Sea | Wavewalkers | walk to towns of other faiths to preach; a town whose faith runs low may convert (a zealous one drives them out) |
    | Forest | Green Hermits | plant out thin woods and tend the orchards (more apples) |
    | Storm | Storm Guard | armed: hunt wolves, keep watch, escort the town's pilgrims, ride out against outlaws and in holy wars |
    | Moon | Moon Scribes | copy books: research and knowledge |
    | Earth | Stonebrothers | help with the town's building works and repairs |
- **Competition with a bias toward trade**: territories expand as villages grow and slowly recede if a town's population declines, letting nature and new settlers reclaim the outskirts. Overlapping borders and
  chopping on a neighbour's land hurt relations. Trade caravans exchange surpluses and improve relations a lot.
  Wolf pelts are a prized trade good (worth about five loads of anything else, six in autumn and winter).
  Rich tribes gift food to starving neighbours. Plunder raids happen only when a tribe is hungry *and* a neighbour
  is hated, so they are rare.
- **Soldiers** (Weaponry + Barracks; about one per 15 people, more under a Hothead, after a raid, or with
  vassals) wear iron caps and carry spears. They walk the village bounds, drill at the barracks and hunt down
  wolves that come close. Raiders that run into them often die or flee empty-handed, and raids are led by
  soldiers when a tribe has them. A tribe with two or more soldiers and food to spare may march on a hated
  rival, or, if it knows Feudal law, on a much weaker neighbour to make it **bend the knee**.
- **Lords, vassals and the crown**: a Town or City with Feudal law can take vassals. Small, friendly tribes may
  **swear fealty** on their own (more readily when threatened or starving), or be forced to bend the knee by
  soldiers. Vassals pay daily tribute in food (and wood when they have plenty), are protected (raiding a vassal
  angers its lord), and never raid within their realm. A kindly lord is loved; a Hothead lord is resented, and a
  vassal that comes to hate its lord, or outgrows it, **breaks free**, and has a year's **truce**: no one may march
  on it while it rebuilds. Defeat settles the old feud, so a conquered vassal is bitter but no longer at war with
  its lord. Within a realm, cutting wood on the lord's or a vassal's land isn't poaching. Two lords compete for the
  small tribes in
  between. A lord whose realm holds every other tribe, or 60% of the island with at least two vassals, is
  **crowned King or Queen** of the island: festivals across the realm, happier subjects, dearer tribute. The crown
  passes to the next ruler of the capital ("Long live Queen Ida"), falls if the realm shrinks below 40% of the
  island, and strong rival lords may defy it.
- **Events**: plagues, crop blight, droughts, wildfires, famines, wolves, house fires, storms, bitter winters and
  old age (see *Hard times* below). Crowded or unhappy tribes produce **outcasts**, who walk off to found a new
  tribe somewhere free. A new band gives itself two seasons before it thinks of joining a friendly town; one that
  lasts a year makes the History screen. Dead tribes leave ruins that slowly fade.

## Land and harvest

- **Crops**: every field grows one crop: **wheat, barley, hops, turnips, carrots, cabbage or beets**, each with its
  own look when ripe. A crop takes about a week to ripen (hops twice that, and autumn sowings longer). Farmers sow
  through spring and early summer and pick whatever the town is short of: grain, vegetables, or barley and hops
  for the brewery. In winter the fields lie fallow.
- **Soil**: each field has a fertility (worn out, fair, good, rich) that sets its yield. Grain and hops tire the
  soil, cabbage and carrots a little; turnips and beets restore it, and a winter's rest helps. Worn-out fields look
  dry and cracked. Farmers put a tired field down to turnips or beets (wise ones always; with **Crop rotation**
  everyone does, and never sows grain after grain).
- **The larder**: harvests go into raw stores (grain, vegetables, apples, barley, hops). Each day the households
  cook from them: fresh vegetables and apples first, then bread or porridge, and a share of the **ale**, which was
  "liquid bread" and counts as nourishment. Meat comes from hunters and herders, fish from fishers, and berries
  count as fruit. Raw stores spoil slowly; a **granary** keeps them three times as long and lets the town hold more.
- **A varied diet**: the town remembers what it has been eating across five food groups (bread and porridge,
  vegetables, fruit, meat, fish). With four or five groups on the table, people live longer, recover from sickness
  faster and are happier. With two or fewer, the opposite. Towns trade for what their table lacks.
- **The food trades** (from **Milling** and **Brewing**):
  - **Windmill** (miller): grain to flour. **Bakery** (baker): flour to bread, about 60% more food than porridge.
  - **Orchards**: apple trees that blossom in spring and, once they're a year old, bear apples every autumn.
    Farmers pick them.
  - **Brewery** (brewer): barley and hops to ale. **Winery** (brewer): apples to wine.
  - **Tavern** (innkeeper): pours ale and wine every evening. Some townsfolk stop for a drink on the way home,
    which cheers the town (and its festivals) but makes for drunken brawls and a little more crime. Taverns,
    breweries and wineries draw traders, and outlaws too, who carry off casks when they raid.
- **Trade goods**: grain, vegetables, apples, barley, hops, ale and wine join food, wood, stone and pelts, each
  valued by worth (a cask of wine is worth five loads of turnips).
- **Harvest festival**: every autumn, once the fields are in, each farming town celebrates the harvest (with ale,
  if it has any). Celebrations cost food and gold (see *City life*).
- **Irrigation**: with Irrigation, a field within three tiles of open water, a well or a water tower (or ten of an
  aqueduct) gets a ditch along its edge when it is sown: a bigger harvest, and it keeps growing through a drought.

## Woods

- **Felling**: a woodcutter fells a young or ordinary tree, leaving a stump. Only old growth can spare a load and
  keep standing. Trees take a couple of seasons to grow back, and none grow in winter.
- **Clearing**: in the wilds stumps sprout again, but on a tribe's own land nobody tends them: they are grubbed out
  and the ground opens up. Settlements slowly push the woods back, and their woodcutters walk further for timber.
- **Foresters** (from Town on): plant saplings in a woodlot on the town's own land when its woods run thin (out past
  the houses, beside the woods, clear of the fields and buildings). While a town keeps foresters its stumps grow
  back, twice as fast as in the wilds. When the stores need wood, foresters thin the old growth without felling it.
- **The wilds come back**: old woods seed the open land beside them, and burnt wild land reseeds as saplings.
  A woodlot is still kindling: a town fire can become a wildfire.

## Mines

- **Mines** (Smithing): a town with mountains within reach digs a mine into a foothill at the mountain face (a
  Town or City may work two). Most hold **iron**; one in five **strikes gold**. Up to three miners work a shaft.
- **Iron** goes to the stores. A workshop's tools (more wood and stone per load, faster repairs) need iron on
  hand, and smiths wear a little away mending them. Soldiers and guards fight harder in iron blades and mail, and
  their kit needs a little iron every few days. Miners only dig iron while the town wants it; towns without a
  mine buy it from those with one. Outlaws who raid a town carry off iron for their own blades.
- **Gold** goes straight into the treasury (and a coin into the miner's purse). A gold seam runs out in well
  under a year; an iron seam lasts years. A worked-out mine is abandoned and the town looks for a new seam.
- **Cave-ins**: now and then the roof comes down, hurting or killing a miner and damaging the mine. Reckless
  miners and a mine in poor repair make it likelier; Engineering halves it.
- Traders now won't haul goods to a town whose stores are already overflowing with them.

## Fishing boats

![Fishing boats out on the deep water, lines over the side](docs/boats.png)

- Each **dock** (Boatbuilding) keeps a boat; a big harbour town (Town or City of 40+) builds a second dock.
- On a fair morning a fisher takes the boat out: it sails across open water to the best fishing ground in reach
  (deep water holds the most), lowers the nets for a few hours and comes home with a catch several times a shore
  fisher's, more for a talented fisher and a bigger town. You can watch the boats out on the water. Other fishers
  fish from the dock or the shore.
- Grounds get **fished out** and slowly restock (the deep sea more slowly than the shallows).
- Boats stay in harbour in **winter**, in a **storm**, and late in the day; a storm that blows up while they're out
  sends them running for home. Seers (Mysticism) keep some boats in during a year of storms.
- The sea is dangerous: now and then a boat is **lost at sea** with its fisher, more often in a year of storms or
  with a reckless hand at the tiller.
- Boats aren't saved: a boat at sea when the device restarts just comes home, and its fisher steps ashore.

## Hard times

Life is deliberately harder for big, rich towns, so that the island's population rises and falls instead of just
filling up.

- **Upkeep**: weather, winter and age wear buildings down (wooden ones about twice as fast as stone, docks fastest,
  storm years faster). Worn buildings show cracks; at 0 they collapse into ruins. Builders mend the worst first
  (a plank, or a stone for stone buildings) before carrying on with projects and roads, so towns always need some.
- **Fire**: hearths, lamps and dry thatch start house fires, more often in big towns, in winter and in droughts.
  Wildfires and lightning set roofs alight too, and in a lawless town an arsonist might. Flames grow, damage the
  building and throw sparks onto neighbouring roofs and fields. Up to four able villagers run to fight a fire with
  buckets (better with a well, much better near a **water tower** or with running water, or in the rain), and
  the alarm wakes a few sleepers at night. Wet roofs near a water tower catch fewer sparks. A burnt-out building
  becomes a ruin; a scorched one is mended by the builders.
- **Spoilage**: stored food rots unless it is eaten or traded away: quickly in summer, slowly in winter, half as
  fast with a storehouse and again with Preservation. Whatever the granaries can't hold (about 25 meals a person)
  rots fast.
- **Winter**: every home burns firewood each night (stone houses 2, huts and tents 3, more if draughty or in a
  blizzard). Woodcutters stockpile in autumn. Furs stretch the wood further and wear out over the winter. About
  one winter in four is **bitter** and needs twice the wood. A tribe that runs out of firewood leaves families
  cold: they lose health, and fall sick more and more often the longer they freeze.
- **Blight**: about one growing season in four, a field is struck. Blight spreads to neighbouring fields, and
  blighted fields give no food until farmers burn the stalks (it's their first job). Crop rotation halves it.
- **Storms**: every fourth year is a **year of storms**: twice the rain and frequent gales (and blizzards in
  winter). Each storm batters buildings (docks worst), sets roofs alight with lightning, floods low fields and hurts
  people caught outside. Most outdoor workers shelter at home; the reckless and the brave don't. Seers
  (Mysticism) and rites (Occultism) reduce the harm. Ordinary years have the odd storm too.
- **Wolves** live in the deep forest. Their numbers follow the sheep (and wild game): more pastures, more wolves.
  They prefer sheep (a herder close by may drive them off), then deer and boar. A wolf that has gone hungry for
  a few days stalks lone travellers out in the wilds (more boldly at night); only a starving wolf ventures onto a
  tribe's own land. Grown-ups fight back: many drive the wolf off, and the tough ones (soldiers, hunters, the brave
  and strong) often kill it, more so with Weaponry. Otherwise it mauls them, and sometimes kills, especially
  children. A wolf that's been driven off, or has mauled someone, usually backs away and goes back to hunting game
  for a day, but not always: a **starving** wolf (five days without a meal) can't be scared off, only killed, and
  never lets go; a wolf with a child or an unarmed old person down usually keeps at it. Old folk fight back
  weakly. Help arriving saves them: two people together, or anyone armed, scare wolves off. Hunters go after wolves that come near (and hunt more
  when wolves are about); a wolf fights back. Wolves that find nothing to eat for over a week die off. The
  island's flocks are capped at 40 sheep so the wild game and wolves keep their place.
  Wolves keep to the woods and their edges (within two tiles of standing trees) and only cross open, cleared land
  once they are starving. A town that clears its woods is safer from wolves, and pays for it in timber; a pasture
  beside the forest loses sheep.
- **Filth and crime**: crowding breeds **filth**: more people, packed streets, livestock, homelessness and foul
  water add to it; wells, a bathhouse, Sanitation, running water and sewers clean it up. Big towns also breed
  **crime**: thieves raid the stores (and furs) more often, sly and reckless folk turn to theft, fights break out
  more, and arson appears. Soldiers on watch and Feudal law keep crime down, and temples help a little. Both lower
  happiness. See *City life* below.
- **Bears** den in the caves under the mountains and keep to the peaks and foothills: rare (two at most), and as
  strong as four wolves. One swipe can kill. They maul anyone who comes too close alone, but leave groups alone,
  and hunters leave them be. Alone, only an armed fighter has a real chance of killing one, and a tough one may
  drive it off bloodied. Bears sleep through the winter and come out of their dens hungry and short-tempered in
  early spring. Outlaws camped in a cave live next door to one.
- **Winter passes**: in winter, snow closes the mountains. No one can cross them until spring, so a town behind
  the peaks is cut off from trade, raids and help, and travellers caught out have to go around.

## City life

The bigger a town grows, the harder it is to keep healthy and content, and the better the rewards for a city that
manages it. The tribe page shows a town's **Water** (how many of its people clean water reaches), **Crowding** (how
packed its ground is, weighted by its size: a big, dense city scores highest) and **Fun** (cheer from its venues).

- **Contentment**: crowds, noise and strangers weigh on a big town (a little for every two people past 25), and
  people expect more as the town climbs the eras. A tavern, a temple, a market, a good table and a good night out
  make up for it; a city that offers none of those slides toward discontent, crime and outcasts.
- **Clean water**: a stream serves a dozen people, each **well** 20 more and each **water tower** 25 (Town on).
  An **aqueduct** (a City's work: Aqueducts, 300 gold) brings running water to everyone. Short of water, people
  queue and grumble, and drink from the ditch: more filth, more and harsher sickness.
- **Sickness**: how often an outbreak starts depends on crowding, filth, clean water and the season; **sewers**
  (Plumbing, 400 gold, a City with an aqueduct) cut it by more than half. How deadly it is depends on how packed the
  streets are, the filth, clean water, and above all whether the sick are **tended**: each doctor at a clinic can
  look after three patients and each surgeon at a hospital five. When the sick outnumber them, the rest lie alone,
  get worse faster and recover more slowly. A neglected, crowded city loses people in every outbreak; a
  well-run one hardly any. In a crowded city (Crowding 30+) an outbreak may turn into a **great plague**, the more
  crowded the likelier: it spreads three times as fast and hits harder, quickly outnumbering the doctors. It goes
  on the History screen with its toll.
- **Entertainment** (a town keeps one of each; each serves so many people and pays its performers daily from the
  treasury, and one the treasury can't pay stays dark):
  - **Dance hall** (Village, Brewing; 60 gold, serves 40): cheer, and couples meet: more births.
  - **Fight pit** (Village; 30 gold, serves 30): built under a fighting chief or in a big town. Bouts let off steam
    (half the brawls), and the town takes a cut of the wagers, but it adds a little crime, and now and then a
    fighter is hurt or killed.
  - **Theatre** (Town, Drama; 150 gold, serves 60): the most cheer of the smaller venues, a little learning, and
    less crime.
  - **Brothel** (Town, Currency; 60 gold, serves 30): never under a pious or principled ruler; built where graft
    runs high, devotion is low or the ruler is greedy or sly. It pays a tax, but adds crime, erodes devotion and
    spreads sickness.
  - **Arena** (City, Engineering; 500 gold, serves 120): the biggest cheer of all, and games at every celebration.
- **Celebrations** (the holy day, the harvest, a new era, a coronation) cost food and gold, more for a bigger town
  (a feast for everyone, decorations and musicians): a hamlet's feast costs a few coins, a city's over a hundred.
  A town that can't pay holds a humble feast of bread and ale; one with no food to spare can't celebrate at all,
  and its people notice.
- **The treasury**: a town lives on its levy and market dues, tolls, gold from its mines, the pit's and the
  brothel's cut, and a golden age. Performers' wages grow with the town. A fat treasury tempts the officials: each
  day a little of whatever gold the town doesn't need (beyond 500 and 10 a head) goes missing, more where graft
  runs high, so hoarding doesn't pay and a city has to keep earning to keep its venues lit.
- **A compact town**: the island has room for 250 buildings in all, so towns tidy up as they grow: wells an
  aqueduct has replaced are filled in, and towns keep at most three pastures (the island's flocks are capped
  anyway) and three orchards.
- **A golden age**: a City of 50 or more that keeps its people very content (happiness 85+), its streets clean
  and its crime low enters a **golden age**: more trade and gold, faster learning and research, and more children.
  It fades if happiness falls below 70, crime takes hold or famine strikes.

## Law and outlaws

- **Crimes**: theft (from the stores, and a little for the thief's own purse), assault (brawls), arson, and
  murder (a brawl gone too far: sociopaths sometimes, the quarrelsome and reckless now and then). Not every
  criminal is caught: it is harder in big, crowded towns and when guards can be bought, and easier with soldiers,
  Feudal law and **city guards** (a guardhouse in a City recruits 1 guard per 12 people; a full guard adds 30% to
  the chance). Sly and calculating criminals slip away more often. Each conviction goes on the villager's record.
- **Sentences** depend on the crime, the record (repeat offenders are treated far more harshly), the offender's
  standing (leaders' families, the wealthy, soldiers, traders and the educated get off lighter) and the ruler's
  temper (Hotheads, sociopaths and the impatient are harsh; the empathic, nurturing and patient are lenient; the
  pious would rather banish than hang). Possible sentences: a short spell in jail (4–8 days), a long one (16–80 days,
  about 1–7 seasons), **banishment** (cast out to the outlaws, or onto a boat never to be seen again), or death (hanged,
  or beheaded by a Hothead). With no room in the cells, a short sentence becomes a flogging and a long one
  banishment.
- **Corruption**: a greedy, devious or sly ruler, and crime and wealth around them, make justice for sale. The rich
  **buy pardons** (the ruler pockets half), or **pay a poor soul to take the blame** and go to jail in their place.
  A principled ruler can't be bought. Corruption also lets thieves slip away and makes soldiers skim the loot.
- **Trial by combat**: someone of standing (or a brave soul) facing the gallows or banishment may demand it. The
  town's champion is its best soldier or guard, or anyone game, paid from the treasury. A rich convict may hire a
  better sword. Both walk to the town square with swords; one dies. If the convict's side wins, they go free.
- **Jails and dungeons**: a jail (from Village on) has 6 cells and needs a jailor. A City whose jail is bursting
  rebuilds it as a dungeon with 20 cells and 3 jailors. Prisoners serve their time hidden away and walk free
  afterwards, back into their town. Prisons kill: the daily chance of dying from a knifing, jail fever or hunger
  starts small and grows with every season served, so only the toughest and meanest (Strong, Hardy, Brave,
  Quarrelsome, Sociopath) last for years. The dungeon is crueller still, and crowding, famine and too few jailors
  make it worse. Some prisoners break out (more often the sly, reckless and brave, or when jailors are short), and
  cellmates may follow; escapees become outlaws.
- **Prisoner trade**: a town with full cells pays a friendly neighbour with spare cells to hold its convict. The
  prisoner is marched over in chains under a soldier escort, and is a prized target for outlaws.
- **Running costs**: barracks and guardhouses eat (rations for the garrison), and jails burn wood (and dungeons
  stone) every day. Soldiers, guards and jailors draw wages from the treasury.
- **Gold**: the treasury fills from a small levy, market dues, trade tolls and tribute. It pays for ransoms,
  champions and holding prisoners elsewhere. Villagers earn purses from wages, trade, stipends and theft.
- **Outlaw bands** (dark hoods, knives) form from banished convicts, escapees, dying tribes, outcasts led by known
  criminals, hardened criminals who run off, and rough castaways. A band has no territory, can't be befriended,
  and lives at a hideout with a stash in the forest or in a cave under the mountains (caves have bears, forests
  wolves). Its **Captain** (strong, notorious, charming or ruthless) decides who rides out to raid, who guards
  the loot and who forages, and who gets the best kit (bought with loot) and the first share of food. In lean times
  the least favoured go hungry, fights break out, members desert, and a challenger may knife the captain. A gang
  of one or two folds into a bigger band or drifts away.
- **A gang's name**: every band has its own **infamy**, built from its numbers, how well armed its raiders are,
  its deeds (hold-ups, raids and kidnappings; failed ones count too, and old deeds slowly fade) and how fearsome
  its captain is. Most new outlaws (the banished, escapees, runaways, rough castaways) head for the most feared
  gang. The ambitious (Charming, Sociopath, Restless) instead seek out a weak gang whose captain they could topple,
  or start their own, and soon challenge the captain if they're strong enough. A feared gang (35%+) **demands
  protection money**: a timid or calculating ruler pays (the town is then left alone for a year, and its
  corruption creeps up); a brave, hot-headed or principled one refuses, and the gang comes for that town next.
  Feared gangs also get their ransoms paid more readily, and at a higher price. A ruler with a taste for glory
  (Hothead, Brave, Quarrelsome, Reckless) may send the soldiers after the most infamous gang on the island even
  if it never troubled them. Bringing a feared gang down wins the town glory (happier, more devout, a rich reward
  for the ruler), and a burnt-out gang is feared less.
- **The bounty**: when a gang grows so prolific (60%+ infamy) that at least two towns have the swords to act,
  rival rulers set their differences aside and put a bounty on its captain. While the hunt lasts, towns don't
  raid each other, old rivals warm to one another, and every town with soldiers (and half its city watch) rides
  against the gang. Whoever cuts down the captain claims the bounty (gold from every other town, their
  gratitude, and glory at home). The hunt ends when the captain falls or the gang's name fades.
- **Banditry**: bands ambush caravans and prisoner transports (they avoid guarded wagons unless the gang is big
  enough), robbing cargo and purses, freeing prisoners to join them, and **seizing important travellers for
  ransom**. The ruler weighs the price against the captive's standing, their own feelings and character
  (Principled rulers won't deal with outlaws, Hotheads send soldiers instead). If no ransom comes in time, the
  captive is killed, let go, or joins their captors. Hungry bands raid a town's outskirts. A well-guarded town
  with a name for safety deters them, a crooked one invites them, and a big, well-armed gang may chance a hard
  target anyway.
- **Fighting back**: with outlaws about, loaded wagons travel with an escort or two (routinely after recent
  trouble). A town the bandits have hit sends its soldiers to **burn out the camp**. They fight whoever is there,
  take some bandits alive for the jail, free the captives, and bring back the stash, minus whatever sticks to their
  fingers (more with corruption, a greedy soldier, or one who dislikes the ruler). The band then has to find a
  new camp.
- **Infamy** is a city's reputation for crime and corruption. It drifts slowly (about two years to settle) and
  sticks mostly to big towns and cities. An infamous city gets fewer and smaller caravans (traders only come
  armed, or not at all), loses its newcomers, castaways and migrants, sees more people leave and fewer children
  born, has lower morale, attracts bandits, and shames its vassals. Uncontrolled crime and rampant corruption can
  bring a great city down.
- **Chronicle**: notable events are logged with dates. Tap an entry to jump to where it happened.
- **History**: each town's population is recorded every season for the last 40 years, and the island's turning
  points (towns founded and lost, eras reached, rulers, successions and coups, houses rising and falling,
  vassals, gold strikes, crime taking hold, bounties, storm years) are kept as milestones long after the chronicle
  has moved on. The History screen (menu) draws a line per town in its colour (a new town in an old slot gets a
  new line), with year marks, today's towns underneath, and the last 40 milestones newest first: drag to scroll,
  tap one to go there. On an older island the milestones start from what the chronicle still remembers.

## Controls (touch)

| Gesture | Action |
|---|---|
| Drag | Pan the camera |
| Tap a villager | Follow them. The panel shows name, age, job, current activity, health and food. **▶** = next tribe member, **✕** = stop |
| Tap a building | Show that tribe's panel. Tap the panel to open the Tribes screen |
| Long-press | Toggle zoom (1× overview / 2× close-up) |
| Tap the top bar | Open the menu, or go back from any screen |
| Tap a news toast | Jump to that event |

**Menu**: Island map (tap to travel; villagers show as dots, burning buildings flicker) · Tribes (stocks, pelts,
gold, happiness, relations, and Crown / Lord / vassal; outlaw bands are listed too; tap a tribe for its detail page:
ruler, realm, faith, filth, crime, soldiers, repairs, cold or fire alerts, gold, graft (corruption), cells, guards,
infamy and hostages, research progress and field, discoveries, and a scrollable list of members, leader first
then oldest to youngest, with age, job (or Prisoner / Hostage) and traits; tap a member to follow them) ·
Chronicle · God powers · Follow someone · Auto tour · Speed (x1/2/4/8/16) · History · Sound volume ·
Nature sounds · Brightness · New island (tap twice).

**Auto tour**: after 60 s without input, the camera starts following interesting villagers (traders,
migrants, the sick), visits villages and jumps to dramatic events. Touch the screen to take over.

**God powers** use *faith* (+1 each dawn, more from priests and pilgrims; max 20, +5 for each cathedral): Rain (2,
also puts out burning buildings), Bless (3), Heal (2), Lightning (1, sets roofs alight), Grow forest (1), Plague (2),
Exodus (4), Settlers (6). Pick a power, then tap the target on the map. Cast at a holy site (within 3 tiles), a power
costs half.

## Sound

The speaker connector (GPIO26, onboard amp) plays a small synth: soft chimes for births, a low bell for deaths,
coins for trades, a fanfare for a new era, an ominous chord for plague, and thunder. Nature sounds are
birdsong by day, crickets on summer nights and rain hiss. Set the volume, or turn nature sounds off, in the menu.

The amp can draw more current than a weak USB port or hub supplies, which causes brownout resets: the screen
flashes on and off. The firmware protects against this. Output is capped, the speaker ramps up gently 2.5 s after
boot, and after a brownout reset the board boots with sound off and the backlight dimmed, and says so on screen.
For sound, power the CYD from a port directly on the PC or a phone charger.

**Volume.** The onboard amp has high fixed gain, and the ESP32 DAC is only 8-bit. Very quiet levels can't be
made in software without the sound turning grainy, so "Quiet" is the softest clean setting. To make it softer,
put a resistor in series with the speaker (one leg of the speaker wire): 22 Ω roughly halves the loudness,
47–100 Ω makes it gentle. Then use Med or High in the menu for the cleanest sound.

## Persistence

The world auto-saves to the ESP32's internal flash (LittleFS) every 5 minutes and resumes after a power cycle.
No SD card is needed. Time does not pass while the board is unpowered. Saves from every earlier version (v6 on)
are migrated automatically; the save is v17 (about 80 KB). If a save can't be read, it is kept as `/world.bak`
rather than overwritten.

### The SD card archive (optional)

With a microSD card in the CYD's slot (FAT32; any size), each island gets a folder on the card,
`/miniworld/island-<seed>/`:

- `chronicle.txt`: **every** chronicle entry, in full: the screen keeps only the last 40, cut to 42 letters.
  One line each: date, town, entry; milestones are marked `*`. An island that already had a past starts its file
  with what the device still remembered.
- `history.csv`: each town's population, once a season, for the island's whole life (the History screen keeps 40
  years).
- `saves/Y0092.bin`: a copy of the whole world at the start of each in-game year (about 80 KB each, so a card holds
  hundreds of thousands). `R` over serial lists them, `R<year>` restores one (and `R0` undoes that). Balance tests
  (`b`) leave no trace in the archive.
- `saves/latest.bin`: a copy of every save (each autosave, every 5 minutes), and `/miniworld/last.txt` names the
  island the device ran last. If the chip boots without a save (another program was flashed in between and wiped
  it, or the flash was erased), MiniWorld puts that copy back and carries on from it, losing at most 5 minutes.
  Only a program that formats or rewrites the SD card itself can break this.

The chronicle is written every few seconds, so a power cut loses at most the last few entries. Without a card,
nothing changes. A 64 GB card comes formatted exFAT, which the ESP32 can't read: send `F FORMAT` over serial to
erase it and format it FAT32 (a few seconds), or format it FAT32 on a PC.

## Build & flash

```bash
pio run -e cyd -t upload
```

### Serial console (921600 baud)
`s` stats (per tribe: jobs, specialists, ruler, filth, crime, cold, repairs, pelts, vassals, births and deaths,
gold, corruption, infamy, cells, guards, jailors, bandits, hostages; island: wolves, sheep, storm, crown, and
deaths by cause since boot) · `P` profile (time spent per part of the sim since the last `P`) · `g` chronicle · `f<days>` fast-forward · `b<days>` balance test (simulate, then restore; add `mix` to give every town a different spirit, `orders` to found every cathedral town's order at once, `alt` to shift the spirits) ·
`L` reload last save · `a<n>` play sound n · `v<0-4>` volume · `u` UI state · `x<n>` speed · `w` save · `n` new island ·
`t x y` tap · `l x y` long-press · `d x0 y0 x1 y1` drag · `p` screenshot · `r` raw touch log ·
`c` show touch calibration · `k` recalibrate touch · `i` toggle display inversion · `o` look at a boat at sea (or a
dock) · `o1` look at a mine · `os<0-5>` look at a holy site · `D` SD card status · `G` the end of the island's chronicle file on the card ·
`R` list the yearly backups · `R<year>` restore one · `R0` undo a restore · `F FORMAT` erase and format the SD card
(FAT32).

`tools/cyd.py COM3 shot out.png` grabs a PNG screenshot over USB. `tools/preview_island.py out.png <seeds>`
previews island generation on the PC.

### Hardware notes
- Display: ILI9341 on HSPI, configured in `platformio.ini`. If your board is the 2-USB variant (ST7789) and the
  screen stays white or shows wrong colours, change `-DILI9341_2_DRIVER=1` to `-DST7789_DRIVER=1` and add
  `-DTFT_INVERSION_ON=1`.
- Display colours: this unit needs display inversion (on by default). Console command `i` toggles it.
- SD card: the slot is on the VSPI pins (SCK 18, MISO 19, MOSI 23, CS 5), so the SD card gets the VSPI bus.
- Touch: XPT2046 on pins 25/39/32/33/36, read in software (bit-banged SPI), since the SD card has the second
  hardware SPI bus and the display the first. GPIO25 is also DAC channel 1, so the audio
  driver keeps that channel disabled (it returned only zeros otherwise). On first boot an on-screen calibration asks you to press four crosses, and the result is stored in NVS.
  **To recalibrate, hold a finger on the screen while the board boots**, or send `k` over serial.
  `r` logs raw touch values and `c` prints the current calibration.

## Code map
| File | What |
|---|---|
| `src/game.h` | All world data structures and constants (the whole world is one `World` struct, saved as-is) |
| `src/worldgen.cpp` | Island noise, tribe site selection |
| `src/sim.cpp` | BFS pathfinding, villager AI, tribe economy and decisions, events, god powers |
| `src/render.cpp` | Palette-indexed pixel art, day/night and seasonal palettes, 40-line band renderer with DMA double buffering, particles, weather |
| `src/ui.cpp` | Touch gestures, camera, panels, screens, auto tour |
| `src/audio.cpp` | 8-voice synth through I2S → built-in DAC |
| `src/persist.cpp` | LittleFS save/load and the migrations from older saves |
| `src/sdcard.cpp` | The SD card archive: full chronicle, history, yearly backups, a copy of every save and restore (also at boot when the chip has lost its save); formatting |
