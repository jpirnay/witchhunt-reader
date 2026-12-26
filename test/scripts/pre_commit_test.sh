#!/usr/bin/env bash
# .githooks/pre-commit in throw-away repositories: the SDK pin must not slip back to the commit that an
# out-of-date freeink-sdk folder is on, and an intended pin change must still commit.
#
# Usage: test/scripts/pre_commit_test.sh [hook]    (default: the hook of this checkout)
set -euo pipefail

root="$(git rev-parse --show-toplevel)"
hook="${1:-$root/.githooks/pre-commit}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
# Git for Windows does not know Git Bash's /tmp inside a file:// address.
if command -v cygpath >/dev/null; then work="$(cygpath -m "$work")"; fi

# Nothing of the user's own git settings may decide a case.
export GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL="$work/gitconfig" GIT_EDITOR=true
unset SDK_PIN_BACK
cat >"$GIT_CONFIG_GLOBAL" <<'EOF'
[user]
	name = test
	email = test@example.invalid
[protocol "file"]
	allow = always
[advice]
	detachedHead = false
EOF

# The SDK: old - new - newer, and aside, which leaves the line at old.
sdk="$work/sdk"
git init -q -b witchhunt "$sdk"
sdk_commit() {
  git -C "$sdk" commit -q --allow-empty -m "$1"
  git -C "$sdk" rev-parse HEAD
}
old="$(sdk_commit old)"

# The app: `topic` leaves master while the pin is old. master then pins new; both change notes.txt, so a
# merge stops for a conflict that has nothing to do with the SDK.
base="$work/base"
git init -q -b master "$base"
cd "$base"
git config core.hooksPath .githooks
git submodule --quiet add -b witchhunt "file://$sdk" freeink-sdk
mkdir .githooks bin
cp "$hook" .githooks/pre-commit
# Stands in for clang-format, which this test does not need.
cat >bin/clang-format-fix <<'EOF'
#!/usr/bin/env bash
sed -i 's/unformatted/formatted/' code.cpp
EOF
chmod +x .githooks/pre-commit bin/clang-format-fix
echo start >notes.txt
echo formatted >code.cpp
git add -A
git update-index --chmod=+x .githooks/pre-commit bin/clang-format-fix
git commit -q --no-verify -m start
git switch -q -c topic
echo topic >notes.txt
git commit -q --no-verify -am topic
git switch -q master

new="$(sdk_commit new)"
newer="$(sdk_commit newer)"
git -C "$sdk" switch -q -c aside "$old"
aside="$(sdk_commit aside)"
git -C "$sdk" switch -q witchhunt

echo master >notes.txt
git add notes.txt
git update-index --cacheinfo "160000,$new,freeink-sdk"
git commit -q --no-verify -m "pin new"
# From here on master pins new, and the freeink-sdk folder is on old and has never heard of new.

pin() { git rev-parse "$1:freeink-sdk"; }

same() {
  [[ "$1" == "$2" ]] || {
    echo "$3: got $2, want $1"
    exit 1
  }
}

# The hook stops the command and says what to do; nothing is committed.
refused() {
  local before
  before="$(git rev-parse HEAD)"
  if "$@" >out.log 2>&1; then
    echo "went through: $*, pin $(git log -1 --format=%s "$(pin HEAD)" 2>/dev/null || pin HEAD)"
    exit 1
  fi
  same "$before" "$(git rev-parse HEAD)" "HEAD after a refused commit"
  grep -q SDK_PIN_BACK out.log || {
    echo "refused for another reason: $(cat out.log)"
    exit 1
  }
}

# Runs the commands the hook's message gives, as a reader of it would.
follow_the_advice() { eval "$(sed -n 's/^    \(git .*\)/\1/p' out.log)"; }

sdk_folder_to() {
  git -C freeink-sdk fetch -q origin
  git -C freeink-sdk checkout -q "$1"
}

merge_master() {
  ! git merge "${1:-master}" >/dev/null 2>&1 || {
    echo "the merge was meant to stop for a conflict"
    exit 1
  }
  echo both >notes.txt
}

# --- The two ways the pin slipped back ---

# The hook re-staged every staged path, the old folder too.
case_merge_with_conflict_keeps_the_new_pin() {
  git switch -q topic
  merge_master
  git add notes.txt
  git commit -q --no-edit
  same "$new" "$(pin HEAD)" "pin of the merge"
}

case_merge_concluded_with_add_all_is_refused() {
  sdk_folder_to "$old"
  git switch -q topic
  merge_master
  git add -A
  refused git commit -q --no-edit
  follow_the_advice
  git commit -q --no-edit
  same "$new" "$(pin HEAD)" "pin after the advice"
  same "$new" "$(git -C freeink-sdk rev-parse HEAD)" "SDK folder after the advice"
}

case_commit_all_with_an_old_folder_is_refused() {
  sdk_folder_to "$old"
  echo more >>notes.txt
  refused git commit -q -am more
  follow_the_advice
  git commit -q -am more
  same "$new" "$(pin HEAD)" "pin after the advice"
}

# The usual state after `git switch` or `git pull`: the folder has not even fetched the new pin.
case_commit_all_with_a_folder_that_never_fetched_is_refused() {
  echo more >>notes.txt
  refused git commit -q -am more
  follow_the_advice
  git commit -q -am more
  same "$new" "$(pin HEAD)" "pin after the advice"
}

# --- The same in a linked worktree, where git hands the hook GIT_DIR ---

to_linked_worktree() {
  git worktree add -q ../linked "$1"
  cd ../linked
  git submodule --quiet update --init
}

case_merge_with_conflict_in_a_linked_worktree() {
  to_linked_worktree topic
  merge_master
  git add notes.txt
  git commit -q --no-edit
  same "$new" "$(pin HEAD)" "pin of the merge"
}

case_commit_all_in_a_linked_worktree_is_refused() {
  to_linked_worktree topic
  git merge -q -X ours --no-edit master
  same "$new" "$(pin HEAD)" "pin of the merge"
  echo more >>notes.txt
  refused git commit -q -am more
  follow_the_advice
  git commit -q -am more
  same "$new" "$(pin HEAD)" "pin after the advice"
}

# --- What must still go through ---

case_a_newer_pin_commits() {
  sdk_folder_to "$newer"
  git commit -q -am "pin newer"
  same "$newer" "$(pin HEAD)" "pin"
}

case_a_pin_on_an_sdk_branch_commits() {
  sdk_folder_to "$aside"
  git commit -q -am "pin aside"
  same "$aside" "$(pin HEAD)" "pin"
}

case_an_intended_step_back_commits() {
  sdk_folder_to "$old"
  SDK_PIN_BACK=1 git commit -q -am "pin old"
  same "$old" "$(pin HEAD)" "pin"
}

case_a_commit_that_leaves_the_sdk_alone() {
  echo unformatted >code.cpp
  git add code.cpp
  git commit -q -m code
  same formatted "$(git show HEAD:code.cpp)" "committed code"
  same "$new" "$(pin HEAD)" "pin"
}

case_without_the_sdk_checked_out() {
  git clone -q -b topic "file://$base" ../bare
  cd ../bare
  git config core.hooksPath .githooks
  echo unformatted >code.cpp
  git commit -q -am code
  same formatted "$(git show HEAD:code.cpp)" "committed code"
  merge_master origin/master
  git add -A
  git commit -q --no-edit
  same "$new" "$(pin HEAD)" "pin of the merge"
}

# Each case has its own copy, so they run side by side.
names=()
pids=()
for name in $(compgen -A function case_); do
  mkdir "$work/$name"
  (
    cp -r "$base" "$work/$name/app"
    cd "$work/$name/app"
    "$name"
  ) >"$work/$name.log" 2>&1 &
  names+=("$name")
  pids+=("$!")
done

fails=0
for i in "${!names[@]}"; do
  name="${names[$i]}"
  if wait "${pids[$i]}"; then
    echo "ok    ${name#case_}"
  else
    echo "FAIL  ${name#case_}"
    sed 's/^/        /' "$work/$name.log"
    fails=1
  fi
done

if ((fails)); then exit 1; fi
echo "pre-commit: all cases pass"
