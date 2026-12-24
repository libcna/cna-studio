# SPDX-License-Identifier: MS-PL
# Read by tools/verify-example.sh, which has `play` and `expect`, in the directory the game was built in.
shows='the island, the cave, the lighthouse, the saved game, talking, the pause and a key of the player'"'"'s own'

# The three parts of the story, each from the game that the one before saved.
part() {
    local keys="$root/examples/Beacon/Tools/Won/$1"
    mkdir -p "played/$1"
    if [[ -f "$keys.json" ]]; then cp "$keys.json" "played/$1/save.json"; fi
    play "$1" "$(($(tail -1 "$keys.txt" | cut -d' ' -f2) + 5))" "--save-directory=$1" < "$keys.txt"
}
part Island & part Cave & part Lighthouse & wait
expect Island.log "loaded scene 'Cave'"
expect Island/save.json '"cell.keeper": true'
expect Cave/save.json '"cell.cave": true'
expect Lighthouse.log "loaded scene 'End'"
# The keeper knows the way: with all three cells found, it stands at the lighthouse half a minute later.
mkdir -p played/keeper; cp "$root/examples/Beacon/Tools/Won/Lighthouse.json" played/keeper/save.json
play keeper 2100 --save-directory=keeper < <(printf '%s\n' '30 +Enter' '32 -Enter')
python3 - played/keeper.json <<'P'
import json, math, sys
world = {e['name']: e['position'] for e in json.load(open(sys.argv[1]))['entities']}
door, keeper = world['Lighthouse Door'], world['Keeper']
assert math.hypot(door[0] + 4 - keeper[0], door[2] + 2.2 - keeper[2]) < 0.7, f'the keeper stands at {keeper}'
P
[[ "$(tail -1 played/Lighthouse.log)" == *"loaded scene 'Menu'"* ]] || { echo "after the end there is no menu"; cat played/Lighthouse.log; exit 1; }
[[ ! -e played/Lighthouse/save.json ]] || { echo "a story that is over can still be continued"; exit 1; }

# The lamp wants three cells. In the pause the jump gets another key, which counts at once and after the pause.
play pause 260 --scene=Scenes/Island.cnascene --save-directory=pause < <(printf '%s\n' '20 +Escape' '22 -Escape' '30 +Down' '32 -Down' '35 +Down' '37 -Down' '40 +Down' '42 -Down' '45 +Down' '47 -Down' \
    '50 +Enter' '52 -Enter' '60 +J' '62 -J' '70 +Escape' '72 -Escape' '230 +J' '232 -J')
expect pause/settings.json '"input.Jump"'
python3 - played/pause.json <<'P'
import json, sys
world = {e['name']: e for e in json.load(open(sys.argv[1]))['entities']}
assert not world['Pause']['active'], 'Escape did not end the pause'
assert world['Explorer']['position'][1] > 1.5, f"J does not jump: {world['Explorer']['position']}"
P
