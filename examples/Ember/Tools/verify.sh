# SPDX-License-Identifier: MS-PL
# Read by tools/verify-example.sh, which has `play` and `expect`, in the directory the game was built in.
shows='menu, settings, three levels, saved game, losing and the end'

# Two sounds down and back in the settings, and then a new game: down to Settings, the music one step lower, back, up again.
play menu 120 --save-directory=menu < <(printf '%s\n' '5 +Down' '7 -Down' '10 +Enter' '12 -Enter' '20 +Left' '22 -Left' '25 +Down' '27 -Down' '30 +Down' '32 -Down' '35 +Enter' '37 -Enter' \
    '40 +Down' '42 -Down' '45 =Žofie' '50 +Down' '52 -Down' '55 +Enter' '57 -Enter' '65 +Up' '67 -Up' '70 +Up' '72 -Up' '80 +Enter' '82 -Enter')
expect menu.log "loaded scene 'Level1'"
python3 - played/menu <<'P'
import json, pathlib, sys
kept = json.loads(next(p for p in pathlib.Path(sys.argv[1]).iterdir() if 'settings' in p.name).read_text())
values = kept.get('values', kept)
assert abs(values['volume.Music'] - 0.7) < 0.01 and values['shake'] is False and values['player'] == 'Žofie', f'the settings kept are {kept}'
P

# Each level is won, and the next is where the saved game goes on.
for level in 1 2 3; do
    keys="$root/examples/Ember/Tools/Won/Level$level.txt"
    frames=$(($(tail -1 "$keys" | cut -d' ' -f1) + 90))
    play "level$level" "$frames" "--scene=Scenes/Level$level.cnascene" --save-directory=saves < "$keys"
    expect "level$level.log" "loaded scene '$([[ $level == 3 ]] && echo End || echo "Level$((level + 1))")'"
    if [[ $level == 1 ]]; then
        play continue 60 --save-directory=saves < <(printf '%s\n' '10 +Enter' '12 -Enter')
        expect continue.log "loaded scene 'Level2'"
    fi
done
expect level3.json 'sparks out of the dark'

# Who only stands there is found by a beetle again and again, loses, is told, and may begin again.
play lost 5400 --scene=Scenes/Level2.cnascene --save-directory=lost < /dev/null
python3 - played/lost.json <<'P'
import json, sys
world = json.load(open(sys.argv[1]))['entities']
panel = next(e for e in world if e['name'] == 'Lost')
assert panel['active'], f"three lives lost, and the game goes on: {next(e['position'] for e in world if e['name'] == 'Hero')}"
P
play again 5450 --scene=Scenes/Level2.cnascene --save-directory=lost < <(printf '%s\n' '5400 +Enter' '5402 -Enter')
[[ $(grep -c "loaded scene" played/again.log) == 2 ]] || { echo "Light it again did nothing"; cat played/again.log; exit 1; }
