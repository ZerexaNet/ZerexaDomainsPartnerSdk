use serde_json::Value;
use std::fmt;

/// Every error the SDK returns.
#[derive(Debug)]
pub enum Error {
    /// An argument was missing or invalid; no request was sent.
    InvalidArgument(String),
    /// The server answered with an error status, or with `success: false`.
    Api(ApiError),
    /// No response arrived.
    Network(NetworkError),
}

/// The server's error response.
#[derive(Debug, Clone)]
pub struct ApiError {
    /// HTTP status code.
    pub status: u16,
    /// Server error code such as `DOMAIN_NOT_FOUND`, when one was sent.
    pub code: Option<String>,
    pub message: String,
    /// Seconds the server asked to wait before retrying, when given.
    pub retry_after_seconds: Option<f64>,
    /// True for a banned account.
    pub banned: bool,
    /// Decoded response body, or `None` when it was not a JSON object.
    pub body: Option<Value>,
}

/// A request that got no response.
#[derive(Debug, Clone)]
pub struct NetworkError {
    /// True when the request timed out.
    pub timeout: bool,
    pub message: String,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Error::InvalidArgument(msg) => write!(f, "invalid argument: {msg}"),
            Error::Api(e) => match &e.code {
                Some(code) => write!(f, "{} (HTTP {} {})", e.message, e.status, code),
                None => write!(f, "{} (HTTP {})", e.message, e.status),
            },
            Error::Network(e) if e.timeout => write!(f, "request timed out: {}", e.message),
            Error::Network(e) => write!(f, "request failed: {}", e.message),
        }
    }
}

impl std::error::Error for Error {}

impl Error {
    /// The server error code, if this is an API error that carried one.
    pub fn code(&self) -> Option<&str> {
        match self {
            Error::Api(e) => e.code.as_deref(),
            _ => None,
        }
    }
}

pub(crate) fn invalid(msg: impl Into<String>) -> Error {
    Error::InvalidArgument(msg.into())
}
