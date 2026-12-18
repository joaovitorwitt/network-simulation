# Shell functions for scripted recordings of the designer on display :7.
# Source it from a step script: `source tools/screenshots/lib.sh`.
# Coordinates are window pixels (the window is at 0,0 on the 1280x800 display).
# OUT is the folder for screenshots and recordings. See docs/screenshots.md.

export DISPLAY=:7
OUT=${OUT:-$PWD}
XT=${XT:-$HOME/xt}
W="netsim designer"

# Pause between steps, in seconds.
p() { sleep "$1"; }

# shot NAME: saves the whole display as $OUT/NAME.png.
shot() { ffmpeg -loglevel error -y -f x11grab -video_size 1280x800 -i :7 -frames:v 1 "$OUT/$1.png"; }

# record SECONDS FILE: records the display in the background; `wait $REC` waits for it.
record() {
    ffmpeg -loglevel error -y -f x11grab -framerate 15 -video_size 1280x800 -i :7 -t "$1" \
        -c:v libx264 -pix_fmt yuv420p "$2" &
    REC=$!
}

# to_gif VIDEO GIF: a small GIF for a pull request.
to_gif() {
    ffmpeg -loglevel error -y -i "$1" -vf \
        "fps=8,scale=960:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96[p];[b][p]paletteuse=dither=bayer" \
        "$2"
}

# mv X Y: moves the pointer there in two steps: a single jump can lose the next click.
mv() { "$XT" "$W" m $(($1 - 2)) $(($2 - 1)) s 60 m "$1" "$2" s 100 >/dev/null; }

# c X Y [X Y...]: left click at each point.
c() {
    while [ $# -ge 2 ]; do
        "$XT" "$W" m $(($1 - 2)) $(($2 - 1)) s 60 m "$1" "$2" s 60 c 1 s 250 >/dev/null
        shift 2
    done
}

# t TEXT: types TEXT into the focused field (lowercase letters, digits, . / - and space).
t() {
    local text="$1" args=() ch ks i
    for ((i = 0; i < ${#text}; i++)); do
        ch="${text:$i:1}"
        case "$ch" in
            .) ks=period ;; /) ks=slash ;; -) ks=minus ;; " ") ks=space ;; :) ks=colon ;;
            *) ks="$ch" ;;
        esac
        args+=(k "$ks" s 20)
    done
    "$XT" "$W" "${args[@]}" >/dev/null
}

# key NAME, ctrl NAME, ctrlshift NAME: a key press, with modifiers.
key() { "$XT" "$W" fo s 100 k "$1" s 200 >/dev/null; }
ctrl() { "$XT" "$W" fo s 100 kd Control_L s 50 k "$1" s 50 ku Control_L s 300 >/dev/null; }
ctrlshift() {
    "$XT" "$W" fo s 100 kd Control_L kd Shift_L s 50 k "$1" s 50 ku Shift_L ku Control_L s 300 >/dev/null
}

# focus: gives the designer the keyboard back after a file dialog closed.
focus() { "$XT" "$W" fo s 100 >/dev/null; }

# zpick PATH open|save [SHOT]: chooses PATH in the zenity file dialog that is open.
# Save dialogs focus the name field; open dialogs need Ctrl+L for the location field.
zpick() {
    mv 400 200
    "$XT" "$W" p s 200 >/dev/null
    if [ "$2" = open ]; then "$XT" "$W" kd Control_L s 50 k l s 50 ku Control_L s 200 >/dev/null; fi
    "$XT" "$W" kd Control_L s 50 k a s 50 ku Control_L s 100 k BackSpace s 100 >/dev/null
    t "$1"
    p 0.4
    "$XT" "$W" kd Shift_L k End ku Shift_L s 100 k Delete s 300 >/dev/null
    [ -n "${3:-}" ] && shot "$3"
    "$XT" "$W" k Return s 300 >/dev/null
    p 2
    mv 600 560
    p 0.5
    focus
}
