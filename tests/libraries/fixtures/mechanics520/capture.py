from pathlib import Path
import subprocess as sp
import sys
REVISION="3c3272df409baab18add0cabddad1b748dc05a0f"
root=Path.cwd()
output=Path(sys.argv[1]).resolve()
if output == root or root in output.parents:
    raise SystemExit("Write the capture source outside the checkout")
def previous(name):
    return sp.check_output(["git","show",REVISION+":"+name])
for name in ("examples/native/mechanics520/rules.json","examples/native/mechanics520/maps/workshop.json"):
    if previous(name) != (root/name).read_bytes().replace(b"\r\n",b"\n"):
        raise SystemExit("Use the original Workshop rules and map")
source=previous("tests/libraries/mechanics520_actions_tests.cpp").decode("utf-8")
point="const auto bytes=live->serialize();"
assert source.count(point)==1
emit=r"""
        if (!cow) {
            const std::string file = std::string(kDeterministicSimulation ? "fixed-" : "float-")
                                   + std::to_string(tick) + ".sav";
            std::ofstream out(file, std::ios::binary);
            out.write(bytes.data(), std::streamsize(bytes.size()));
            out.close();
            AIVERSE_TEST_CHECK(out);
        }"""
output.write_text("#include <fstream>\n"+source.replace(point,point+emit),encoding="utf-8")
