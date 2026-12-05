/*
 * Nanogear - C++ web development framework
 *
 * Copyright (C) 2008-2009 Lorenzo Villani.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * A small two-resource site with logging and an optional worker pool.
 * Usage: simple [port] [workerThreads]
 *
 * workerThreads defaults to 0: resource handlers run on the reactor thread.
 *
 * Logging is controlled with NANOGEAR_LOG, e.g.
 *   NANOGEAR_LOG=debug ./simple
 *   NANOGEAR_LOG='info,nanogear.http.access=off' ./simple
 */

#include <nanogear/application.h>
#include <nanogear/resource.h>
#include <nanogear/request.h>
#include <nanogear/response.h>
#include <nanogear/representation.h>
#include <nanogear/status.h>
#include <nanogear/router.h>
#include <nanogear/logger.h>
#include <nanogear/http/httpserver.h>

#include <cstdlib>

using namespace nanogear;

class RootResource : public Resource {
public:
    RootResource() : m_representation("<h1>Simple example</h1><br/><a href=\"/second\">Another resource</a>", "text/html") {}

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

class SimpleApplication : public Application {
public:
    SimpleApplication(int argc, char** argv) : Application(argc, argv) {}

    virtual Resource* createRoot() {
        static Logger& log = Log::get("simple.app");
        NG_LOG_DEBUG(log, "building the resource tree for a request");
        Router* router = new Router();
        router->attach("/", new RootResource());
        router->attach("/second", new SecondResource());
        return router;
    }
};

int main(int argc, char** argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 8080;
    int workers = argc > 2 ? std::atoi(argv[2]) : 0;

    SimpleApplication app(argc, argv);
    app.setServer(http::HttpServer_Create(port, workers > 0 ? workers : 0));
    return app.exec();
}
