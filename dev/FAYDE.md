# Shoot, reload: the fastest NAC and the Fayde

MW2 behaviour for every gun whose action is worked between shots (pump, bolt).
No code names either trick.

## Rules

1. **Reload is taken at once** after a shot, during the blast or the pump/bolt.
   The fire cycle is abandoned; the gun still owes its action.
2. **The reload's delayed action (MW2's).** When a reload starts on a gun
   that still owes its action, the action is settled after the gun's own
   action length (its fire cycle from opening to close, MW2's
   rechamberBoltTime), counted on the reload's clock and capped by the first
   round of the reload's first segment or that segment's end (its start, or a
   magazine's one segment where there is none: MW2 arms it in RELOAD_START and
   RELOADING alike, 0x575C50). Nothing is placed by hand. It lands like a
   note: the busy lock goes on that command, and the debt is settled in the same
   step as a queued round - so a swap finishing on that command skips both. A
   knife pressed on that command is lost and the action is paid (MW2's knife
   check refuses any command whose weapon delay runs out, iw4x 0x5776ED).

The NAC and the Fayde fall out of the existing ordering in `PM_Weapon`, which
is MW2's: a swap always stamps a real holster, a note or delayed action can
release the lock on the same command, and a holster whose lock is gone finishes
before the reload's delayed work. That is why the fastest NAC swaps instantly
yet the gun still owes its whole pump when it comes back. The fire cycle's own
close note works the same way: it releases the lock on its command but its
chambering commits with the fill, so the NAC off the pump or bolt is instant
and also comes back owing the whole action; one command later the chambering is
kept, and the swap is an ordinary holster.

## The cases (8 ms commands, through the real `PM_Weapon`)

The shot is command 0; each time is the command an event lands on. The plain
refire lets the trigger go on the action's last command and pulls it on the
next; the reloads are pressed on the command after the shot; YY is Y on one
command and back on the next, and the Fayde fires on the command after that.

| | SPAS | M300 |
|---|---|---|
| plain refire, waiting for the pump/bolt | 960 ms | 944 ms |
| no reload, NAC off the pump/bolt (close note) | 936 ms | 664 ms |
| ...and swapping back | full pump | full bolt |
| instant reload, NAC on the first round in | 616 ms | 1808 ms |
| **instant reload, Y on the settle command: fastest NAC** | **464 ms** | **608 ms** |
| ...and swapping back | full pump | full bolt |
| instant reload, YY one command later: Fayde, fires at | 488 ms | 632 ms |
| instant reload, YY before the settle | pumps again | bolts again |

Every time is from MW2's own data: the SPAS is `spas12_mp` (the shot 469, the
pump 467 with its shell 449 into it, a reload start of 1000 with its own shell
at 600) and the M300 `cheytac_mp` (the shot 50, the bolt 865 with its round 600
into it, one magazine reload of 2267 with the magazine at 1799). The settle
comes out at 449 ms into the SPAS reload (its pump's own 449, before the
start's shell at 600) and 600 ms into the M300's (its bolt, before the
magazine). The reload's delayed action that pays it re-arms the first round
from that command, the round's time less the action's (MW2's 0x576850, its
overshoot dropped), so the SPAS's shell comes 151 ms after the settle, a
command after an ordinary reload's at 8 ms, and the M300's magazine 1199 ms
after it. The SPAS Fayde fires at 51% of a plain refire, as MW2's does.
Retiming a gun's fire cycle or reload moves every row automatically. The two
rows without a reload include MW2's READY command between the shot and its
action: the shot ends READY on its last command and the pump or bolt starts
from READY on the next (`ShouldBeFiring`, then `CheckForRechamber`). Every shot
here is a fresh pull: the SPAS and the M300 are single shot (MW2's fireType),
so a trigger held from the shot starts the pump or bolt on the shot's last
command and fires nothing until it is let go; let go on the action's last
command and pulled on the next, it fires at the plain refire. YY, the Fayde's
included, readies the gun with its time zeroed, which lets a held trigger fire
at once (MW2's `PM_Weapon_Idle`).
