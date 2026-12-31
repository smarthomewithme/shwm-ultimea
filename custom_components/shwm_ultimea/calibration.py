"""Guided, read-only qualification; no guessed SET and no personal identifiers."""
from dataclasses import dataclass, field
from .protocol import Identity, ProtocolError, REGISTRY

STEPS = ("volume", "mode", "source")

@dataclass
class Calibration:
    identity: Identity
    baseline: dict[str, bytes]
    origin: str = "ha_ble_guided"
    observations: dict = field(default_factory=dict)

    def verify_identity(self, identity):
        if identity != self.identity:
            raise ProtocolError("Device identity changed; restart calibration")

    def record(self, name, changed, restored):
        if name not in STEPS or name not in self.baseline:
            raise ProtocolError("Unsupported calibration step")
        original = self.baseline[name]
        current = changed.get(name)
        final = restored.get(name)
        if current is None or final is None or current == original or final != original:
            raise ProtocolError("Change and restoration not independently observed")
        if name == "volume" and (len(original)!=1 or len(current)!=1 or abs(original[0]-current[0])!=1):
            raise ProtocolError("Change volume by one step only")
        self.observations[name] = {"baseline": original.hex(), "changed": current.hex(), "restored": final.hex()}

    def report(self):
        return {"schema":1,"registry_revision":REGISTRY["revision"],"origin":self.origin,
                "identity": self.identity.report(),
                "baseline":{k:v.hex() for k,v in self.baseline.items()},
                "observed": dict(self.observations), "verified_writes": [],
                "status":"observed_not_control_qualified"}
