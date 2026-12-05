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
#include <nanogear/server.h>

#include <nanogear/router.h>
#include <nanogear/resource.h>
#include <nanogear/representation.h>
#include <nanogear/directoryresource.h>
#include <nanogear/status.h>

#include <nanogear/http/httpserver.h>

using namespace nanogear;

class DirectoryApplication : public Application {
public:
    DirectoryApplication(int argc, char** argv) : Application(argc, argv) {}
    
    virtual Resource* createRoot() {
        DirectoryResource* directory = new DirectoryResource(".");
        directory->setIndexName("index.html");
        return directory;
    }
};

int main(int argc, char** argv) {
    DirectoryApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create());
    return app.exec();
}

