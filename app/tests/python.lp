#script (python)
import json
from clingo.symbol import Number

def square(lib, x):
    return Number(lib, x.number * x.number)

def main(lib, ctl):
    ctl.ground()
    print(json.dumps({"result": str(ctl.solve())}))
#end.

p(@square(3)).
:- not p(9).
