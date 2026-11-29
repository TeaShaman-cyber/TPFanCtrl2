# Advisory C++ change-risk proxy

Offline GCC/gcov instrumentation of the existing Linux harnesses, Lizard
complexity. Branch-first, line fallback. No native Windows device access.
Original CRAP uses basis paths; compiler branches are a proxy. Each compiler
instance/harness is kept separate; worst observed CRAP is a prioritization
hint, not combined coverage. Missing evidence is UNKNOWN, never measured zero.
Extracted functions must match a unique exact original source span; fake
dependencies are not attributed. Direct header observations are separate.
No threshold gate, no live deployment. Scope: tracked top-level fancontrol
C++ headers and sources. Run from a clean checkout, Python 3.11 with pinned
pytest and lizard from the workflow, GCC/gcov: bash tools/crap/run.sh NEW_DIR.
CI retains raw gcov and generated harness source for review for 14 days.
