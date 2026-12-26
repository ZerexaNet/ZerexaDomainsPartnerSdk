"""Zerexa Domains partner SDK for Python."""

from ._client import (
    DEFAULT_BASE_URL,
    VERSION,
    ZEREXA_DNS_NAMESERVERS,
    ZerexaApiError,
    ZerexaError,
    ZerexaNetworkError,
    ZerexaPartnerClient,
)

__version__ = VERSION
__all__ = [
    "DEFAULT_BASE_URL",
    "VERSION",
    "ZEREXA_DNS_NAMESERVERS",
    "ZerexaApiError",
    "ZerexaError",
    "ZerexaNetworkError",
    "ZerexaPartnerClient",
]
