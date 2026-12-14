"""The texts more than one backend sends to a front, rpc_common's own among
them, in each language (see rpc_common.i18n). A backend's own dictionaries hold
the rest."""
from .ru import STRINGS as ru
from .fr import STRINGS as fr
from .es import STRINGS as es
from .de import STRINGS as de
from .it import STRINGS as it
from .be import STRINGS as be
from .pt import STRINGS as pt

CATALOGS = {"ru": ru, "fr": fr, "es": es, "de": de, "it": it, "be": be, "pt": pt}
