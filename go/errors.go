package partnersdk

import (
	"encoding/json"
	"errors"
	"fmt"
)

// ErrInvalidArgument is wrapped by every validation error returned before a request is sent.
var ErrInvalidArgument = errors.New("partnersdk: invalid argument")

// APIError means the server answered with an error status, or with success: false.
type APIError struct {
	// Status is the HTTP status code.
	Status int
	// Code is the server error code, such as DOMAIN_NOT_FOUND, or "" when none was sent.
	Code    string
	Message string
	// RetryAfterSeconds is set when the server asked the caller to wait before retrying.
	RetryAfterSeconds *float64
	// Banned is true for a banned account.
	Banned bool
	// Body is the raw response body, or nil when it was not JSON.
	Body json.RawMessage
}

func (e *APIError) Error() string {
	if e.Code != "" {
		return fmt.Sprintf("zerexa: %s (HTTP %d %s)", e.Message, e.Status, e.Code)
	}
	return fmt.Sprintf("zerexa: %s (HTTP %d)", e.Message, e.Status)
}

// NetworkError means no response arrived.
type NetworkError struct {
	// Timeout is true when the per-attempt timeout fired.
	Timeout bool
	Err     error
}

func (e *NetworkError) Error() string {
	if e.Timeout {
		return fmt.Sprintf("zerexa: request timed out: %v", e.Err)
	}
	return fmt.Sprintf("zerexa: request failed: %v", e.Err)
}

func (e *NetworkError) Unwrap() error { return e.Err }

func invalid(format string, args ...any) error {
	return fmt.Errorf("%w: "+format, append([]any{ErrInvalidArgument}, args...)...)
}
