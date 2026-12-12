"""Permission engine for mw32011ncpmcp: tiers, allow/deny, single-use confirmation tokens, audit log."""
from __future__ import annotations
import hashlib, hmac, json, os, secrets, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TIERS = ["read", "config", "build", "git", "push"]
RANK = {t: i for i, t in enumerate(TIERS)}
AUDIT_DIR = HERE / "audit"


class Denied(Exception):
    pass


class Policy:
    def __init__(self) -> None:
        path = Path(os.environ.get("NCP_MCP_POLICY") or (HERE / "policy.json"))
        if not path.exists():
            path = HERE / "policy.default.json"
        self.source = str(path)
        self.data = json.loads(path.read_text(encoding="utf-8"))
        tier = self.data.get("tier", "read")
        env = os.environ.get("NCP_MCP_TIER")
        if env in RANK and RANK[env] < RANK.get(tier, 0):  # the environment can only lower the tier
            tier = env
        self.tier = tier if tier in RANK else "read"
        self.allow = set(self.data.get("allow", []))
        self.deny = set(self.data.get("deny", []))
        self.confirm = set(self.data.get("require_confirm", []))
        self._secret = secrets.token_bytes(32)
        self._used: set[str] = set()

    def get(self, key, default=None):
        return self.data.get(key, default)

    def check(self, tool: str, needs: str) -> None:
        if tool in self.deny:
            raise Denied(f"{tool} is denied by policy ({self.source}).")
        if tool in self.allow:
            return
        if RANK[self.tier] < RANK[needs]:
            raise Denied(f"{tool} needs tier '{needs}' but the server runs at '{self.tier}'. "
                         f"Raise `tier` in the policy file ({self.source}); this server will not raise it for you.")

    # --- confirmation tokens: bound to (action, canonical args), single use, 10 minute expiry -------------------
    def _sig(self, action: str, args: dict, exp: int) -> str:
        msg = f"{action}|{json.dumps(args, sort_keys=True, default=str)}|{exp}".encode()
        return hmac.new(self._secret, msg, hashlib.sha256).hexdigest()[:32]

    def needs_confirm(self, action: str) -> bool:
        return action in self.confirm

    def issue(self, action: str, args: dict) -> str:
        exp = int(time.time()) + 600
        return f"{exp}.{self._sig(action, args, exp)}"

    def redeem(self, action: str, args: dict, token: str | None) -> bool:
        if not token or "." not in token or token in self._used:
            return False
        exp_s, sig = token.split(".", 1)
        try:
            exp = int(exp_s)
        except ValueError:
            return False
        if exp < time.time() or not hmac.compare_digest(sig, self._sig(action, args, exp)):
            return False
        self._used.add(token)
        return True


def audit(entry: dict) -> bool:
    try:
        AUDIT_DIR.mkdir(exist_ok=True)
        entry = {"t": time.strftime("%Y-%m-%dT%H:%M:%S"), **entry}
        with open(AUDIT_DIR / "audit.jsonl", "a", encoding="utf-8") as f:
            f.write(json.dumps(entry, default=str)[:4000] + "\n")
        return True
    except OSError:
        return False
