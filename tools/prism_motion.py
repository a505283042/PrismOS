"""Integer reference evaluator for schema-2 motion tracks (Studio authoring).

Input is a validated manifest layer with motion="path". This models the C
pose evaluator, not the image renderer or dynamic PAL actor backend.
"""
def _div(n, d):
    # C signed integer division truncates toward zero.
    return n // d if n >= 0 else -((-n) // d)


def pose(layer, elapsed_ms):
    if not 0 <= elapsed_ms <= 0xffffffff:
        raise ValueError("elapsed_ms must fit uint32")
    keys = layer["track"]
    end = keys[-1][0]
    loop = layer.get("loop", "repeat")
    if loop == "repeat":
        t = elapsed_ms % end
    elif loop == "once":
        t = min(elapsed_ms, end)
    elif loop == "pingpong":
        cycles, t = divmod(elapsed_ms, end)
        if cycles & 1:
            t = end - t
    else:
        raise ValueError("unknown loop")
    i = next((i for i in range(1, len(keys)-1) if t < keys[i][0]), len(keys)-1)
    a, b = keys[i-1], keys[i]
    dt, duration = t-a[0], b[0]-a[0]
    ease = a[5] if len(a) == 6 else 0
    if ease:
        q = dt * 65536 // duration
        inv = 65536-q
        if ease == 1:
            q = q*q//65536
        elif ease == 2:
            q = 65536-inv*inv//65536
        elif ease == 3:
            q = 2*q*q//65536 if q <= 32768 else 65536-2*inv*inv//65536
        elif ease == 4:
            q = 65536 if dt == duration else 0
        else:
            raise ValueError("unknown easing")
        dt, duration = q, 65536
    def interp(j):
        return a[j]+_div((b[j]-a[j])*dt,duration)
    scale = interp(3)
    w = max(1, (layer["width"]*scale+500)//1000)
    h = max(1, (layer["height"]*scale+500)//1000)
    ax, ay = layer.get("anchor", [500,500])
    return interp(1)-(w*ax+500)//1000, interp(2)-(h*ay+500)//1000, w, h, interp(4)
