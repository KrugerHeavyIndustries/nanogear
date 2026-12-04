/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

/*
 * The "simple" example served by the native, reactor based HTTP connector
 * instead of mongoose. Usage: native [port] [workerThreads]
 *
 * workerThreads defaults to 0: resource handlers run on the reactor thread.
 *
 * Logging is controlled with NANOGEAR_LOG, e.g.
 *   NANOGEAR_LOG=debug ./native
 *   NANOGEAR_LOG='info,nanogear.http.access=off' ./native
 */

#include "application.h"
#include "resource.h"
#include "request.h"
#include "response.h"
#include "representation.h"
#include "status.h"
#include "router.h"
#include "logger.h"
#include <http/httpserver.h>

#include <cstdlib>

class RootResource : public Resource {
public:
    RootResource() : m_representation("<h1>Native connector</h1><br/><a href=\"/second\">Another resource</a>", "text/html") {}

    virtual void handleGet(const Request& request, Response& response) {
        N_UNUSED(request)
        response.setStatus(Status::SUCCESS_OK);
        response.setRepresentation(&m_representation);
    }

private:
    Representation m_representation;
};

class SecondResource : public Resource {
public:
    SecondResource() : m_representation("<h1>Another resource</h1>", "text/html") {}

    virtual void handleGet(const Request& request, Response& response) {
        N_UNUSED(request)
        response.setStatus(Status::SUCCESS_OK);
        response.setRepresentation(&m_representation);
    }

private:
    Representation m_representation;
};

class NativeApplication : public Application {
public:
    NativeApplication(int argc, char** argv) : Application(argc, argv) {}

    virtual Resource* createRoot() {
        static nanogear::Logger& log = nanogear::Log::get("native.app");
        NG_LOG_DEBUG(log) << "building the resource tree for a request";
        Router* router = new Router();
        router->attach("/", new RootResource());
        router->attach("/second", new SecondResource());
        return router;
    }
};

int main(int argc, char** argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 8080;
    int workers = argc > 2 ? std::atoi(argv[2]) : 0;

    NativeApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create(port, workers > 0 ? workers : 0));
    return app.exec();
}
