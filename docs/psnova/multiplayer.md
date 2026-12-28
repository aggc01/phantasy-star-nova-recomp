# Playing together

From 0.3.0 Beta you can play quests together, each on your own PC. This is a first version. It has been tried with two
and three players on one local network. Over the internet it depends on your connections (see
[If you don't find each other](#if-you-dont-find-each-other)): tell us how it goes in the
[issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).

## Before you start

- Everyone needs the same version of the recomp.
- Everyone needs their own character. A copy of one save on two PCs doesn't work: the game takes both for one player.
- The Multiplayer Room must be open in your story. It isn't at the very start.

## Turn it on (every player)

1. **F10 → Game → Play online: On.** It is off until you do this. Other players can then see your online name and your
   computer's IP address, as in any peer-to-peer game. Copies that meet over the internet also list their address in
   the public BitTorrent DHT.
2. **Party code:** agree on a word and type the same one on every PC, and you meet only each other. Capitals and spaces
   don't matter. Leave it empty and you meet everyone who is online. You can change it later: it applies the next time
   you go to the Multiplayer Counter.
3. Close the game and start it again. If Windows asks about the firewall, choose **Allow**.

## Form a party

1. On the base, go to the ship door and choose **Multiplayer Room**. Talk at the **Multiplayer Counter** there.
2. One player, the leader, chooses **Form Party**.
3. The others choose **Join Party**, pick the party and confirm. If it isn't in the list, press Start to update the list.
4. When everyone has asked to join, the leader chooses **Member Selection**. You all move to the party's room.

## Start a quest

1. Everyone leaves by the room's door (**Go Outside**) and walks to the **Quest Gate**. You are still in the party.
2. The leader picks the quest and chooses **Start Quest**.
3. When the others see "A quest has been selected", they choose **Depart**.

If the leader quits the game, the others leave the quest too. The game never pauses in co-op: it runs on behind the F10
menu and the weapon wheel, and while another window is in front.

## If you don't find each other

First check that Play online is on, that you started the game again after turning it on, and that the party code is the
same. Then go to the Multiplayer Counter on both PCs, wait a minute, and read **F10 → Game → Online now**:

| Online now says | What it means | What to do |
|---|---|---|
| Linked with 1 other copy | You found each other. | Form and join the party. |
| Looking for other players | Nobody with your party code is online yet. | Your friend goes to the counter too. Compare the code. |
| Found 1 other player, no answer yet | Your friend is online, but one of the two networks keeps the other out. | Open a port, or use a VPN (below). |

**On one network:** allow UDP ports 36580 and 36581 in the firewall.

**Over the internet:** two ordinary home connections usually find each other on their own. Mobile internet, 5G home
internet and some providers and universities put many customers behind one address, and nobody can reach you there. Two
players like that can't connect directly. One player with an open port is enough:

1. The player with the ordinary home connection turns on **F10 → Game → Open a port**. The row says *Open* when the router
   agreed. If the router can't do it, forward **UDP port 36581** to that PC in the router's own settings.
2. Both go to the Multiplayer Counter again.

**Three or four players:** it's enough that everyone reaches one of you, for example the leader. If two of the others can't
reach each other, that player's PC passes on what they send.

**If no port can be opened, use a VPN for friends**, such as Tailscale, ZeroTier or Radmin VPN: both of you install it and
join the same network. Then type the address your friend's PC has in it into **F10 → Game → Friend's address** (one of you
is enough; with three or four, everyone types the leader's), and go to the counter again. Everything between you goes
through the VPN.

## Vita3K

**F10 → Game → Play with: Vita3K** is meant for playing with someone who runs the game in the Vita3K emulator on your
network. It hasn't been confirmed with Vita3K yet. Set it back to **Nova Recomp** to play with other copies of the recomp.
Playing with a real Vita doesn't work.
