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
#include <nanogear/status.h>
#include <nanogear/response.h>
#include <nanogear/request.h>
#include <nanogear/resource.h>
#include <nanogear/representation.h>
#include <nanogear/http/httpserver.h>

#include <iostream>
#include <sstream>

using namespace nanogear;

namespace std {
   ostream& operator <<(ostream& os, const pair<string, string>& p) {
      return os << p.first << " = " << p.second << "<br/>\n";
   }
}

class FormsExample : public Resource {
public:
    virtual void handleGet(const Request& request, Response& response) {
       std::ostringstream parametersString;
       std::copy(request.parameters().begin(), request.parameters().end(), std::ostream_iterator<std::pair<std::string, std::string> >(parametersString));

       std::ostringstream html;
       html <<
"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
"<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n"
"<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"en\">\n"
"<head>\n"
"<title>Forms example</title>\n"
"</head>\n"
"<body>\n"
"<h2>Forms example</h2>\n"
"<h3>Get</h3>\n"
"<form name=\"input\" action=\"/method/get\" method=\"get\">\n"
"Field 1: <input type=\"text\" name=\"field1\" /><br/>\n"
"Field 2: <input type=\"password\" name=\"field2\" /><br/>\n"
"Radio 1: <input type=\"radio\" name=\"radio1\" /><br/>\n"
"<input type=\"submit\" value=\"Submit\" />\n"
"</form>\n"
"<h3>Post</h3>\n"
"<form name=\"input\" action=\"/method/post\" method=\"post\">\n"
"Field 1: <input type=\"text\" name=\"field1\" /><br/>\n"
"Field 2: <input type=\"password\" name=\"field2\" /><br/>\n"
"Radio 1: <input type=\"radio\" name=\"radio1\" /><br/>\n"
"<input type=\"submit\" value=\"Submit\" />\n"
"</form>\n"
"<hr/>\n"
"Method: " << request.method().name() << "<br/>\n"
"Args:<br/><br/>\n" << parametersString.str() << "\n"
"<hr/>\n"
"</body>\n"
"</html>\n";

        m_representation.setHtml(html.str());
       
        response.setStatus(Status::SUCCESS_OK);
        response.setRepresentation(&m_representation);
    }

    virtual void handlePost(const Request& request, Response& response) {
        handleGet(request, response);
    }
private:
   
    Representation m_representation;
};

class FormsApplication : public Application {
public:
    FormsApplication(int argc, char** argv) : Application(argc, argv) {}

    virtual Resource* createRoot() {
        return new FormsExample();
    }
};

int main(int argc, char** argv) {
    FormsApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create());
    return app.exec();
}

