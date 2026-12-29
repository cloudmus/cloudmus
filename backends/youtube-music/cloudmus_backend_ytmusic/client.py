from ytmusicapi import YTMusic
from ytmusicapi.constants import SUPPORTED_LANGUAGES

from rpc_common import errors
from rpc_common.i18n import DEFAULT_LOCALE
from rpc_common.server import BackendError

from . import config
from .i18n import tr, translator

_client: YTMusic | None = None
# get_client()'s in the user's language, and which one that is.
_localized: tuple[str, YTMusic] | None = None


def get_client() -> YTMusic:
    """Returns the cached authenticated YTMusic client, or raises BackendError
    (auth-not-authenticated) if nobody has signed in yet (see auth.py).
    """
    global _client
    if _client is not None:
        return _client

    if config.has_browser_auth():
        _client = YTMusic(auth=str(config.BROWSER_HEADERS_FILE))
        return _client

    raise BackendError(
        errors.AUTH_NOT_AUTHENTICATED,
        tr("Not authenticated: call auth.start first"),
        errors.app_error_data(retryable=False),
    )


def get_localized_client() -> YTMusic | None:
    """The same session answering in the user's language; None if that's
    English, one YouTube Music isn't asked in (Belarusian), or nobody has
    signed in. Only for texts to read: what the backend goes by (release
    types, the mixes' titles) is matched in English.
    """
    global _localized
    language = translator.locale
    if language == DEFAULT_LOCALE or language not in SUPPORTED_LANGUAGES or not config.has_browser_auth():
        return None
    kept = _localized
    if kept is None or kept[0] != language:
        kept = _localized = (language, YTMusic(auth=str(config.BROWSER_HEADERS_FILE), language=language))
    return kept[1]


def says_signed_out(client: YTMusic) -> bool:
    """YouTube's own word that it answers this session as nobody's. Raises
    if it can't be asked."""
    response = client._send_request("account/account_menu", {})
    for service in response.get("responseContext", {}).get("serviceTrackingParams", []):
        for param in service.get("params", []):
            if param.get("key") == "logged_in":
                return param.get("value") == "0"
    return False


def signed_out() -> bool:
    """True when YouTube answers the saved session as nobody's. Cookies
    copied from a browser die once Google replaces them there, and the
    calls then fail in ytmusicapi's parsing (a "Sign in" page isn't what it
    expects) or come back empty — neither says why. Asked only after such
    a failure; anything short of YouTube's own word (no network, no saved
    session, an answer without the flag) is not a sign-out."""
    try:
        return says_signed_out(get_client())
    except Exception:
        return False


def reset_client() -> None:
    """Drops the cached client so the next get_client() re-reads the saved
    session (used after a fresh login or a logout)."""
    global _client, _localized
    _client = None
    _localized = None
