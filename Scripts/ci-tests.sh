#!/usr/bin/env bash
#
# Usage: bash Scripts/ci-tests.sh
# Description: Runs the Automatron tests of the apps on the simulator, for continuous integration on Linux x86_64.
#     Starts the simulator of the SDK of tactility.properties with a virtual display, enables its development
#     server, and runs Scripts/run-tests.py, which installs the apps (their builds are reused) and the tests.
#     The report goes to automatron-report.txt, and to the summary of the job on GitHub Actions.
#

set -u

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
platform=linux-x86_64
report="$root/automatron-report.txt"

if ! command -v xvfb-run > /dev/null; then
    sudo apt-get update -qq && sudo apt-get install -y -qq xvfb > /dev/null || exit 1
fi

# The device client of tt needs it for its TLS identity
if ! python3 -c "import cryptography" 2> /dev/null; then
    python3 -m pip install --quiet cryptography || exit 1
fi

version=$(python3 tt.py sdk | awk 'NR == 1 { print $1 }')
simulator="${TACTILITY_SDK_PATH:-$HOME/.tactility}/sdk/$version/simulator-$platform"
echo "Simulator of SDK $version: $simulator"

# A new simulator has its development server off
server="$simulator/data/tactility/service/development-server"
mkdir -p "$server"
echo "enableOnBoot=true" > "$server/server.properties"

log="$root/simulator.log"
# In a session of its own, so it stops with the display server and nothing else
SDL_AUDIODRIVER=dummy setsid xvfb-run -a python3 tt.py simulator > "$log" 2>&1 &
simulator_pid=$!
stop_simulator() {
    kill -- -"$simulator_pid" > /dev/null 2>&1
}
trap stop_simulator EXIT

python3 Scripts/run-tests.py --simulator "$simulator" --platform "$platform" --install --report "$report"
result=$?

if [ $result -ne 0 ]; then
    echo "::group::Simulator log"
    tail -n 300 "$log"
    echo "::endgroup::"
fi
if [ -n "${GITHUB_STEP_SUMMARY:-}" ] && [ -f "$report" ]; then
    { echo "## Automatron tests ($platform)"; echo '```'; cat "$report"; echo '```'; } >> "$GITHUB_STEP_SUMMARY"
fi
exit $result
