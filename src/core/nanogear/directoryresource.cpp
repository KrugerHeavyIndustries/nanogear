/*
 * Nanogear - C++ web development framework
 *
 * This library is based on Restlet (R) <http://www.restlet.org> by Noelios Technologies
 * Copyright (C) 2005-2008 by Noelios Technologies <http://www.noelios.com>
 * Restlet is a registered trademark of Noelios Technologies. All other marks and
 * trademarks are property of their respective owners.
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

#include <nanogear/directoryresource.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

#include <nanogear/request.h>
#include <nanogear/response.h>
#include <nanogear/bytearray.h>
#include <nanogear/file.h>
#include <nanogear/path.h>
#include <nanogear/datetimeformatter.h>
#include <nanogear/datetimeformat.h> 

using nanogear::ByteArray;
using nanogear::File;
using nanogear::Path;

using std::string;
using nanogear::DateTimeFormat;
using nanogear::DateTimeFormatter;

namespace
{
    /*! Common web content, keyed by lower case extension. */
    const std::unordered_map<string, string>& builtinMimeTypes()
    {
        static const std::unordered_map<string, string> types = {
            {"html", "text/html"}, {"htm", "text/html"}, {"xhtml", "application/xhtml+xml"},
            {"css", "text/css"}, {"js", "text/javascript"}, {"mjs", "text/javascript"},
            {"json", "application/json"}, {"map", "application/json"}, {"xml", "application/xml"},
            {"txt", "text/plain"}, {"md", "text/markdown"}, {"csv", "text/csv"},
            {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"gif", "image/gif"},
            {"webp", "image/webp"}, {"avif", "image/avif"}, {"svg", "image/svg+xml"}, {"ico", "image/x-icon"},
            {"woff", "font/woff"}, {"woff2", "font/woff2"}, {"ttf", "font/ttf"}, {"otf", "font/otf"},
            {"mp3", "audio/mpeg"}, {"ogg", "audio/ogg"}, {"wav", "audio/wav"},
            {"mp4", "video/mp4"}, {"webm", "video/webm"},
            {"pdf", "application/pdf"}, {"zip", "application/zip"}, {"gz", "application/gzip"},
            {"wasm", "application/wasm"},
        };
        return types;
    }

    string toLower(string s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
        return s;
    }

    string htmlEscape(const string& s)
    {
        string out;
        out.reserve(s.size());
        for (char c : s) {
            switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c;
            }
        }
        return out;
    }

    /*! Percent-encode one path segment for use in a URL. */
    string urlEncodeSegment(const string& s)
    {
        static const char hex[] = "0123456789ABCDEF";
        string out;
        for (unsigned char c : s) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 0xF];
            }
        }
        return out;
    }

    /*! Canonical absolute path with symlinks resolved, or empty if it doesn't exist. */
    string realPath(const string& path)
    {
        char resolved[PATH_MAX];
        return ::realpath(path.c_str(), resolved) ? string(resolved) : string();
    }

    /*! \return true if path is root or below it (both canonical) */
    bool isWithin(const string& root, const string& path)
    {
        if (path.compare(0, root.size(), root) != 0)
            return false;
        return path.size() == root.size() || root == "/" || path[root.size()] == '/';
    }

    /*!
     * Split a decoded request path into segments, dropping empty and "."
     * segments. \return false for a path that must not reach the filesystem.
     */
    bool splitRequestPath(const string& ref, std::vector<string>& segments)
    {
        if (ref.find('\0') != string::npos)
            return false;
        std::istringstream in(ref);
        string segment;
        while (std::getline(in, segment, '/')) {
            if (segment.empty() || segment == ".")
                continue;
            if (segment == "..")
                return false;
            segments.push_back(segment);
        }
        return true;
    }
}

DirectoryResource::DirectoryResource(const string& root)
:  m_root(root),
   m_indexAllowed(true)
{
    m_notAllowed.setHtml("<html><head><title>403 Forbidden</title></head><body>"
                         "<h1>Forbidden</h1>"
                         "<p>Unable to display this resource</p>"
                         "</body>");
    m_notFound.setHtml("<html><head><title>404 Not Found</title></head><body>"
                       "<h1>Not Found</h1>"
                       "<p>The requested resource does not exist</p>"
                       "</body>");
}

std::string DirectoryResource::mimeTypeFor(const std::string& fileName) const
{
    string extension = toLower(Path(fileName).getExtension());
    if (extension.empty())
        return "application/octet-stream";

    auto custom = m_mimeMappings.find(extension);
    if (custom != m_mimeMappings.end())
        return custom->second;

    auto builtin = builtinMimeTypes().find(extension);
    if (builtin != builtinMimeTypes().end())
        return builtin->second;

    return "application/octet-stream";
}

void DirectoryResource::handleGet(const Request& request, Response& response)
{
    // Everything outside the root is reported as missing, so its existence isn't revealed.
    auto notFound = [&] {
        response.setStatus(Status::CLIENT_ERROR_NOT_FOUND);
        response.setRepresentation(&m_notFound);
    };

    std::vector<string> segments;
    string root = realPath(m_root);
    if (root.empty() || !splitRequestPath(request.resourceRef(), segments))
        return notFound();

    string target = root;
    for (const string& segment : segments)
        target += "/" + segment;

    // realpath() also resolves symlinks, so one pointing out of the root is caught here.
    string resolved = realPath(target);
    if (resolved.empty() || !isWithin(root, resolved))
        return notFound();

    File pathInfo(resolved);
    if (pathInfo.isFile())
        return representFile(pathInfo, response);
    if (!pathInfo.isDirectory())
        return notFound();

    if (!m_indexName.empty()) {
        string index = realPath(resolved + "/" + m_indexName);
        if (!index.empty() && isWithin(root, index) && File(index).isFile())
            return representFile(File(index), response);
    }

    if (!m_indexAllowed) {
        response.setStatus(Status::CLIENT_ERROR_FORBIDDEN);
        response.setRepresentation(&m_notAllowed);
        return;
    }

    // Links are built from the request path, never from filesystem paths.
    string urlPath = "/";
    for (const string& segment : segments)
        urlPath += urlEncodeSegment(segment) + "/";
    string displayPath = "/";
    for (const string& segment : segments)
        displayPath += segment + "/";

    std::vector<File> files;
    pathInfo.list(files);
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.path() < b.path(); });

    string htmlTableEntries;
    for (const File& entry : files) {
        string row;
        try {
            string name = Path(entry.path()).getFileName();
            bool isDirectory = entry.isDirectory();
            string size = isDirectory ? string("-") : std::to_string(entry.getSize());
            string modified = DateTimeFormatter::format(entry.getLastModified(), DateTimeFormat::ISO8601_FORMAT);
            string suffix = isDirectory ? "/" : "";

            row = "<tr>"
                  "<td class=\"n\"><a href=\"" + htmlEscape(urlPath + urlEncodeSegment(name) + suffix) + "\">"
                  + htmlEscape(name) + "</a>" + suffix + "</td>"
                  "<td class=\"m\">" + modified + "</td>"
                  "<td class=\"s\">" + size + "</td>"
                  "<td class=\"t\">" + (isDirectory ? "Directory" : "File") + "</td>"
                  "</tr>\n";
        } catch (...) {
            continue; // e.g. a broken symlink: leave it out rather than fail the listing
        }
        htmlTableEntries += row;
    }

    m_directoryIndex.setXhtml(xhtmlRepresentation(htmlEscape(displayPath), htmlTableEntries));

    response.setStatus(Status::SUCCESS_OK);
    response.setRepresentation(&m_directoryIndex);
}

void DirectoryResource::representFile(const File& file, Response& response)
{
    std::ifstream in(file.path(), std::ios::binary);
    if (!in) {
        response.setStatus(Status::CLIENT_ERROR_FORBIDDEN);
        response.setRepresentation(&m_notAllowed);
        return;
    }

    ByteArray data(static_cast<std::size_t>(file.getSize()));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    data.resize(static_cast<std::size_t>(in.gcount()));

    // A fresh Representation: setData() never replaces an existing format.
    m_rawFile = Representation(data, MimeType(mimeTypeFor(file.path())));

    response.setStatus(Status::SUCCESS_OK);
    response.setRepresentation(&m_rawFile);
}


std::string DirectoryResource::xhtmlRepresentation(const std::string &title, const std::string& table)
{
   std::ostringstream xhtml;
   xhtml <<
   "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
   "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">"
   "<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"en\">"
   "<head>"
   "<title>Index of " << title << "</title>"
   "<style type=\"text/css\">"
   "a, a:active {text-decoration: none; color: blue;}"
   "a:visited {color: #48468F;}"
   "a:hover, a:focus {text-decoration: underline; color: red;}"
   "body {background-color: #F5F5F5;}"
   "h2 {margin-bottom: 12px;}"
   "table {margin-left: 12px;}"
   "th, td { font: 90% monospace; text-align: left;}"
   "th { font-weight: bold; padding-right: 14px; padding-bottom: 3px;}"
   "td {padding-right: 14px;}"
   "td.s, th.s {text-align: right;}"
   "div.list { background-color: white; border-top: 1px solid #646464; border-bottom: 1px solid #646464; padding-top: 10px; padding-bottom: 14px;}"
   "div.foot { font: 90% monospace; color: #787878; padding-top: 4px;}"
   "</style>"
   "</head>"
   "<body>"
   "<h2>Index of " << title << "</h2>"
   "<div class=\"list\">"
   "<table summary=\"Directory Listing\" cellpadding=\"0\" cellspacing=\"0\">"
   "<thead><tr><th class=\"n\">Name</th><th class=\"m\">Last Modified</th><th class=\"s\">Size</th><th class=\"t\">Type</th></tr></thead>"
   "<tbody>"
    << table <<
   "</tbody>"
   "</table>"
   "</div>"
   "<div class=\"foot\">Nanogear</div>"
   "</body>"
   "</html>";

   return xhtml.str();
}
