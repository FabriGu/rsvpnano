#pragma once

#include <Arduino.h>
#include <WebServer.h>

#include "lab/pager/PagerNet.h"
#include "lab/pager/PagerSession.h"

// The Pager's HTTP API (see docs/lab/pager.md):
//   POST /say      a message            GET|POST /meter   a progress lane
//   POST /ask      a yes/no question    GET /answer       its answer
//   GET  /status   JSON                 GET /debug        text, for bring-up
//   GET  /         a tiny HTML form
namespace lab::pager::api {

// Adds the routes to `server`. Call once per boot: the WebServer keeps every
// handler it is given, so registering on each entry would pile them up.
void registerRoutes(WebServer &server, PagerSession &session, PagerNet &net);

}  // namespace lab::pager::api
