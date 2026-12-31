"""Model-scoped advanced features, derived from captured protocol evidence."""
from .protocol import REGISTRY, ProtocolError, decode_eq, encode_eq

WIRE=REGISTRY["extension_wire"]

def decode_level(kind,raw):
    spec=WIRE[kind]; n=spec["channels"]; limit=spec["limit"]
    if len(raw)!=4*n:raise ProtocolError("Invalid signed-level reply")
    levels=[]
    for i in range(n):
        low=int.from_bytes(raw[i*3:i*3+1],"little",signed=True)*10
        step=raw[i*3+1]; high=raw[i*3+2]*10
        value=int.from_bytes(raw[3*n+i:3*n+i+1],"little",signed=True)
        if (low,step,high)!=(-limit,10,limit) or not low<=value<=high:
            raise ProtocolError("Unknown signed-level capability")
        levels.append(value)
    return levels

def decode_standby(raw):
    if len(raw)<5 or len(raw)!=3+2*raw[2] or raw[2]>24:
        raise ProtocolError("Unknown standby table")
    current=int.from_bytes(raw[:2],"little")
    choices=[int.from_bytes(raw[i:i+2],"little") for i in range(3,len(raw),2)]
    if not choices or current not in choices:raise ProtocolError("Invalid standby state")
    return current,choices

def validate(kind,raw):
    if kind in ("tone","surround","height"):return decode_level(kind,raw)
    if kind=="standby":return decode_standby(raw)
    if kind=="xupmix":
        if raw not in (b"\x00",b"\x01"):raise ProtocolError("Invalid X-Upmix")
        return raw[0]
    if kind in ("custom_eq","style"):return decode_eq(raw)
    raise ProtocolError("Unsupported advanced feature")

def prepare(kind,raw,index,value,control):
    before=validate(kind,raw)
    if kind in ("tone","surround","height"):
        limit=WIRE[kind]["limit"]
        if type(value) is not int or type(index) is not int or not 0<=index<len(before) or not -limit<=value<=limit or value%10:
            raise ProtocolError("Invalid level target")
        before[index]=value
        return bytes(v&255 for v in before)
    if kind=="standby":
        if type(value) is not int or value not in before[1]:raise ProtocolError("Unsupported standby choice")
        return value.to_bytes(2,"little")
    if kind=="xupmix":
        if value not in (0,1):raise ProtocolError("Invalid X-Upmix target")
        return bytes([value])
    profile,gains=before
    if kind=="custom_eq":
        if profile!=control.get("external_eq_profile") or not 0<=index<10 or type(value) is not int or not -60<=value<=60 or value%5:
            raise ProtocolError("Select Custom EQ before editing")
        gains[index]=value
    else:
        if profile!=8:raise ProtocolError("Select Style first")
        presets=REGISTRY["style_presets"][control["style_family"]]
        if value not in presets:raise ProtocolError("Uncaptured Style preset")
        gains=presets[value]
    return encode_eq(profile,gains)

def matches(kind,payload,raw):
    result=validate(kind,raw)
    if kind in ("tone","surround","height"):
        return payload==bytes(v&255 for v in result)
    if kind=="standby":return payload==result[0].to_bytes(2,"little")
    if kind=="xupmix":return payload==bytes([result])
    return raw==payload
