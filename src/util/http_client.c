#include "http_client.h"

#include "../compat/chttp.h"
#include "../compat/ctime.h"
#include "../def/contribute_defs.h"
#include "io_util.h"
#include "string_util.h"
#include <stdlib.h>
#include <string.h>

enum {
  REQUEST_TIMEOUT_SECONDS = 120,
  MAX_HEADERS = 4,
  // max_transient_retries for a request that never gives up on a server that
  // is not answering: see http_client_post_json_persistent.
  RETRY_WITHOUT_LIMIT = -1,
};

// How long a request rides out a server that is not answering: a transport
// failure or a 5xx is retried HTTP_CLIENT_MAX_TRANSIENT_RETRIES times, waiting
// 1, 2, 4, ... seconds and never more than HTTP_CLIENT_MAX_BACKOFF_SECONDS
// between attempts -- about fifteen minutes in all.
//
// It was five retries, 31 seconds, and giving up ends the contribute run. A
// routine birdtest deployment is longer than that: the service is a single
// instance whose old task stops before the new one starts, so every deploy is
// a minute or more of connection failures and 503s from the load balancer.
// Every contributor that asked for a task in that window stopped contributing
// until a person noticed and started it again, and one that was *submitting*
// lost the finished task as well. The budget is sized to outlast a deployment,
// a database failover or a short maintenance window with room to spare; a
// server that is really gone still ends the run, a quarter of an hour later.
int http_client_backoff_seconds(int retry_idx) {
  int seconds = 1;
  for (int doubling_idx = 0;
       doubling_idx < retry_idx && seconds < HTTP_CLIENT_MAX_BACKOFF_SECONDS;
       doubling_idx++) {
    seconds *= 2;
  }
  return seconds < HTTP_CLIENT_MAX_BACKOFF_SECONDS
             ? seconds
             : HTTP_CLIENT_MAX_BACKOFF_SECONDS;
}

int http_client_rate_limit_wait_seconds(int retry_after_seconds) {
  if (retry_after_seconds < 1) {
    return 1;
  }
  return retry_after_seconds < HTTP_CLIENT_MAX_RATE_LIMIT_WAIT_SECONDS
             ? retry_after_seconds
             : HTTP_CLIENT_MAX_RATE_LIMIT_WAIT_SECONDS;
}

struct HttpClient {
  char *base_url;
  char *api_key;
  char *worker_uuid;
  // Rebuilt whenever the identity changes (see http_client_set_worker_uuid).
  // NULL when neither an API key nor a worker UUID is known yet, in which
  // case a request carries no identity header at all.
  char *auth_header;
  // See http_client_set_retry_listener. Only requests that retry reach it, and
  // the heartbeat thread's never do, so it is only ever called from the thread
  // that runs the contribute loop.
  http_client_retry_listener_t retry_listener;
  void *retry_listener_context;
  // See http_client_set_abort_check.
  http_client_abort_check_t abort_check;
  void *abort_check_context;
};

static void rebuild_auth_header(HttpClient *client) {
  free(client->auth_header);
  // An API key attributes work to an account; without one the server tracks
  // the anonymous UUID. Exactly one of the two is sent, never both. A worker
  // that has neither yet -- it has never contributed before, and the server
  // rather than the client assigns the UUID -- sends no identity header, and
  // the server hands one back with the first task (see
  // http_client_set_worker_uuid).
  if (client->api_key) {
    client->auth_header =
        get_formatted_string("Authorization: Bearer %s", client->api_key);
  } else if (client->worker_uuid) {
    client->auth_header =
        get_formatted_string("X-Worker-UUID: %s", client->worker_uuid);
  } else {
    client->auth_header = NULL;
  }
}

HttpClient *http_client_create(const char *base_url, const char *api_key,
                               const char *worker_uuid) {
  // Zeroed: a field added without a line below starts NULL, not garbage.
  HttpClient *client = (HttpClient *)calloc_or_die(1, sizeof(HttpClient));
  client->base_url = string_duplicate(base_url);
  // Trailing slashes would produce a double slash when joined with a path.
  size_t length = string_length(client->base_url);
  while (length > 0 && client->base_url[length - 1] == '/') {
    client->base_url[--length] = '\0';
  }
  client->api_key = api_key ? string_duplicate(api_key) : NULL;
  client->worker_uuid = worker_uuid ? string_duplicate(worker_uuid) : NULL;
  client->auth_header = NULL;
  client->retry_listener = NULL;
  client->retry_listener_context = NULL;
  rebuild_auth_header(client);
  return client;
}

void http_client_set_worker_uuid(HttpClient *client, const char *worker_uuid) {
  free(client->worker_uuid);
  client->worker_uuid = string_duplicate(worker_uuid);
  rebuild_auth_header(client);
}

void http_client_set_retry_listener(HttpClient *client,
                                    http_client_retry_listener_t listener,
                                    void *context) {
  client->retry_listener = listener;
  client->retry_listener_context = context;
}

// Waits out one transient retry, telling the listener first.
// Waits `seconds` a second at a time; false if the abort check asked to give
// up meanwhile.
static bool nap_unless_aborted(const HttpClient *client, int seconds) {
  for (int i = 0; i < seconds; i++) {
    if (client->abort_check &&
        client->abort_check(client->abort_check_context)) {
      return false;
    }
    ctime_nap(1.0);
  }
  return !(client->abort_check &&
           client->abort_check(client->abort_check_context));
}

static bool nap_before_retry(const HttpClient *client, int retry_idx) {
  const int wait_seconds = http_client_backoff_seconds(retry_idx);
  if (client->retry_listener) {
    client->retry_listener(client->retry_listener_context, retry_idx,
                           wait_seconds, /*rate_limited=*/false);
  }
  return nap_unless_aborted(client, wait_seconds);
}

void http_client_set_abort_check(HttpClient *client,
                                 http_client_abort_check_t check,
                                 void *context) {
  client->abort_check = check;
  client->abort_check_context = context;
}

static void push_interrupted(ErrorStack *error_stack) {
  error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                   string_duplicate("the request was interrupted"));
}

static bool may_retry(int transient_retries, int max_transient_retries) {
  return max_transient_retries == RETRY_WITHOUT_LIMIT ||
         transient_retries < max_transient_retries;
}

void http_client_destroy(HttpClient *client) {
  if (!client) {
    return;
  }
  free(client->base_url);
  free(client->api_key);
  free(client->worker_uuid);
  free(client->auth_header);
  free(client);
}

static void perform(HttpClient *client, chttp_method_t method, const char *path,
                    const char *body, int max_transient_retries,
                    int max_rate_limit_retries, ChttpResponse *response,
                    ErrorStack *error_stack) {
  char *url = get_formatted_string("%s%s", client->base_url, path);

  const char *headers[MAX_HEADERS];
  int num_headers = 0;
  if (client->auth_header) {
    headers[num_headers++] = client->auth_header;
  }
  if (body) {
    headers[num_headers++] = "Content-Type: application/json";
  }

  // Zeroed: a field added without a line below starts NULL, not garbage.
  ChttpRequest request = {0};
  request.method = method;
  request.url = url;
  request.headers = headers;
  request.num_headers = num_headers;
  request.body = body;
  request.body_length = body ? string_length(body) : 0;
  request.timeout_seconds = REQUEST_TIMEOUT_SECONDS;
  request.sink = NULL;
  request.sink_context = NULL;

  int rate_limit_retries = 0;
  int transient_retries = 0;

  while (true) {
    ErrorStack *attempt_errors = error_stack_create();
    chttp_request(&request, response, attempt_errors);

    if (!error_stack_is_empty(attempt_errors)) {
      // A transport failure -- DNS, connection refused, timeout. A
      // contributor's link is not necessarily stable, and neither is the
      // server's: see http_client_backoff_seconds.
      if (may_retry(transient_retries, max_transient_retries)) {
        error_stack_destroy(attempt_errors);
        if (!nap_before_retry(client, transient_retries)) {
          push_interrupted(error_stack);
          free(url);
          return;
        }
        // Saturating: a request that retries without limit must not wrap its
        // own count, which only ever indexes the back-off.
        if (transient_retries < HTTP_CLIENT_MAX_TRANSIENT_RETRIES) {
          transient_retries++;
        }
        continue;
      }
      char *message = error_stack_get_string_and_reset(attempt_errors);
      error_stack_destroy(attempt_errors);
      error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED, message);
      free(url);
      return;
    }
    error_stack_destroy(attempt_errors);

    // The worker endpoints are rate limited per identity and a task costs at
    // least two requests, so 429 is reached in normal operation. It is
    // backoff, not an error.
    // A 429 is waited out on the same budget as a transient failure: without
    // limit for a claim, about as long for a submission. It had a budget of
    // its own, five, and exhausting it ended the run on a claim and threw a
    // finished result away on a submission -- where the server was only
    // saying "not so fast", which a busy moment says routinely.
    if (response->status_code == 429 &&
        may_retry(rate_limit_retries, max_rate_limit_retries)) {
      if (rate_limit_retries < HTTP_CLIENT_MAX_TRANSIENT_RETRIES) {
        rate_limit_retries++;
      }
      const int wait =
          http_client_rate_limit_wait_seconds(response->retry_after_seconds);
      chttp_response_destroy(response);
      if (client->retry_listener) {
        client->retry_listener(client->retry_listener_context,
                               rate_limit_retries - 1, wait,
                               /*rate_limited=*/true);
      }
      if (!nap_unless_aborted(client, wait)) {
        push_interrupted(error_stack);
        free(url);
        return;
      }
      continue;
    }

    if (response->status_code >= 500 &&
        may_retry(transient_retries, max_transient_retries)) {
      chttp_response_destroy(response);
      if (!nap_before_retry(client, transient_retries)) {
        push_interrupted(error_stack);
        free(url);
        return;
      }
      if (transient_retries < HTTP_CLIENT_MAX_TRANSIENT_RETRIES) {
        transient_retries++;
      }
      continue;
    }

    free(url);
    return;
  }
}

void http_client_get(HttpClient *client, const char *path,
                     ChttpResponse *response, ErrorStack *error_stack) {
  perform(client, CHTTP_GET, path, NULL, HTTP_CLIENT_MAX_TRANSIENT_RETRIES,
          HTTP_CLIENT_MAX_TRANSIENT_RETRIES, response, error_stack);
}

void http_client_post_json(HttpClient *client, const char *path,
                           const char *body, ChttpResponse *response,
                           ErrorStack *error_stack) {
  perform(client, CHTTP_POST, path, body ? body : "{}",
          HTTP_CLIENT_MAX_TRANSIENT_RETRIES, HTTP_CLIENT_MAX_TRANSIENT_RETRIES,
          response, error_stack);
}

void http_client_post_json_persistent(HttpClient *client, const char *path,
                                      const char *body, ChttpResponse *response,
                                      ErrorStack *error_stack) {
  perform(client, CHTTP_POST, path, body ? body : "{}", RETRY_WITHOUT_LIMIT,
          RETRY_WITHOUT_LIMIT, response, error_stack);
}

void http_client_post_json_once(HttpClient *client, const char *path,
                                const char *body, ChttpResponse *response,
                                ErrorStack *error_stack) {
  // Once means once: a 429 is not waited out either. The heartbeat is the
  // caller, and a heartbeat asleep on a Retry-After holds up heartbeat_stop
  // and so the task's own submission; the next heartbeat is thirty seconds
  // away regardless.
  perform(client, CHTTP_POST, path, body ? body : "{}",
          /*max_transient_retries=*/0, /*max_rate_limit_retries=*/0, response,
          error_stack);
}
