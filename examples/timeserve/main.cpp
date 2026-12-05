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

#include <nanogear/application.h>
#include <nanogear/resource.h>
#include <nanogear/request.h>
#include <nanogear/response.h>
#include <nanogear/representation.h>
#include <nanogear/status.h>
#include <nanogear/router.h>
#include <nanogear/http/httpserver.h>

#include <nanogear/datetimeformat.h>
#include <nanogear/datetimeformatter.h>

using namespace nanogear;

class TimeResource : public Resource {
public:
    virtual void handleGet(const Request& request, Response& response) {
        N_UNUSED(request)

        m_representation.setText(DateTimeFormatter::format(DateTime::now(), DateTimeFormat::RFC1123_FORMAT)); 

        response.setStatus(Status::SUCCESS_OK);
        response.setRepresentation(&m_representation);
    }

private:
    Representation m_representation;
};

class TimeserveApplication : public Application {
public:
    TimeserveApplication(int argc, char** argv) : Application(argc, argv) {}
    
    virtual Resource* createRoot() {
        return new TimeResource();
    }
};

int main(int argc, char** argv) {
    TimeserveApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create(8090));
    return app.exec();
}

