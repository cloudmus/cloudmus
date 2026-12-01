"""Application error code ranges. See docs/protocol.md §9.

Standard JSON-RPC 2.0 codes (-32700..-32600 range) are used as-is via
jsonrpc.make_error and are not redefined here.
"""
from __future__ import annotations

import socket
from typing import Any

# 1000-1099: auth errors
AUTH_NOT_AUTHENTICATED = 1000
AUTH_EXPIRED = 1001
AUTH_FLOW_FAILED = 1002

# 1100-1199: capability errors
CAPABILITY_NOT_SUPPORTED = 1100

# 1200-1299: upstream/network errors
UPSTREAM_UNREACHABLE = 1200
UPSTREAM_RATE_LIMITED = 1201

# 1300-1399: resource errors
RESOURCE_NOT_FOUND = 1300

# 1400-1499: state errors
STATE_INVALID = 1400
DOWNLOAD_CANCELLED = 1410


# data.reason of a track that will not play (docs/protocol.md §9.1, 1.16+)
REASON_UNAVAILABLE = "unavailable"
REASON_OFFLINE = "offline"
# The service refuses this connection: every track would fail alike (2.1+).
REASON_BLOCKED = "blocked"


class OfflineError(Exception):
    """A backend's stream resolution failed because its service can't be
    reached at all (no network, DNS down) — as opposed to the service
    answering "no". Maps to UPSTREAM_UNREACHABLE with reason "offline"."""


def is_offline_failure(exc: BaseException) -> bool:
    """Whether the service couldn't be reached at all, judging by the exception
    or what it wraps (a library's own error around a failed connection). A
    reply with an HTTP error is the service answering, and files aren't the
    network."""
    seen: set[int] = set()
    current: BaseException | None = exc
    while current is not None and id(current) not in seen:
        seen.add(id(current))
        if isinstance(current, (OfflineError, ConnectionError, TimeoutError, socket.gaierror)):
            return True
        if (
            isinstance(current, OSError)
            and type(current).__module__.split(".")[0] in ("requests", "urllib3")
            and getattr(current, "response", None) is None
        ):
            return True
        current = current.__cause__ or current.__context__
    return False


def app_error_data(
    retryable: bool,
    detail: str | None = None,
    track_id: str | None = None,
    reason: str | None = None,
) -> dict[str, Any]:
    data: dict[str, Any] = {"retryable": retryable}
    if detail is not None:
        data["detail"] = detail
    if track_id is not None:
        data["trackId"] = track_id
    if reason is not None:
        data["reason"] = reason
    return data


def in_range(code: int, low: int, high: int) -> bool:
    return low <= code <= high


class ProtocolValidationError(ValueError):
    """Raised by generated rpc_common.generated.models.*.from_dict() when a
    message doesn't match protocol/schema/*.yaml — a required field is
    missing, or a field's runtime type/enum value doesn't match. Carries a
    field path (e.g. "Track.durationMs") and the mismatch in its message."""
