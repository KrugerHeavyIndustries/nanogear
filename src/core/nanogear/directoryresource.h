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

#ifndef DIRECTORYRESOURCE_H
#define DIRECTORYRESOURCE_H

#include <unordered_map>

#include <nanogear/resource.h>
#include <nanogear/representation.h>

class Request;
class Response;

namespace nanogear
{
class File;
}

/*!
 * \class DirectoryResource
 * \brief A resource mapping files under a directory to URI paths
 *
 * DirectoryResource can be used to provide filesystem access to the clients.
 *
 * A typical use-case of this class is to send images, scripts and other data
 * along with an HTML page to the client or just let clients (typically
 * web browsers) browse a directory.
 *
 * DirectoryResource accepts a directory as the 'root' directory and every file
 * contained will be mapped to an URI path.
 */
class DirectoryResource : public Resource
{
public:
	DirectoryResource(const std::string& root);

    /*!
     * Set the root directory on the filesystem
     * \param root An absolute or relative path to a directory on the filesystem
     */
    void setRoot(const std::string& root)
    { m_root = root; }

    /*!
     * \return The absolute path to the root directory
     */
    std::string root() const
    { return m_root; }

    /*!
     * Set the index file name
     * \param indexName Index file name
     */
    void setIndexName(const std::string& indexName)
    { m_indexName = indexName; }

    /*!
     * \return The index file name
     */
    const std::string& indexName() const
    { return m_indexName; }

    /*!
     * Set this to true to display a directory index when no index file is
     * found. If false, this Resource will answer with Status::Forbidden
     * \param indexAllowed Whether or not allow directory index generation
     */
    void setIndexAllowed(bool indexAllowed)
    { m_indexAllowed = indexAllowed; }

    /*!
     * \return True if directory index generation is allowed
     */
    bool isIndexAllowed() const
    { return m_indexAllowed; }

    /*!
     * Extra or overriding MIME types, keyed by lower case file extension
     * without the dot (e.g. "wasm" -> "application/wasm"). These take
     * precedence over the built-in table.
     * \return a modifiable map of file extensions to MIME types
     */
	std::unordered_map<std::string, std::string>& mimeMappings()
    { return m_mimeMappings; }

    /*!
     * \return the MIME type served for fileName, chosen by its extension:
     * mimeMappings() first, then a built-in table of common web types, then
     * "application/octet-stream"
     */
    std::string mimeTypeFor(const std::string& fileName) const;

protected:
    /*!
     * Handle GET request. A file is sent with a MIME type chosen by
     * mimeTypeFor(). A directory is answered with its index file if there is
     * one, otherwise a directory listing if allowed, or 403 if not. Paths that
     * don't exist, contain "..", or resolve (e.g. through a symlink) outside
     * the root are answered with 404.
     */
    virtual void handleGet(const Request& request, Response& response);

private:
    /*!
     * Internal method used to send a file back to the client
     * \param file The requested file, already checked to be within the root
     * \param response A reference to the Response object passed to handleGet
     */
    void representFile(const nanogear::File& file, Response& response);
   
    std::string xhtmlRepresentation(const std::string& title, const std::string& tableBody);

    std::string m_root;
    bool m_indexAllowed;
	 std::string m_indexName;
	 std::unordered_map<std::string, std::string> m_mimeMappings;

    Representation m_notAllowed;
    Representation m_notFound;
    Representation m_directoryIndex;
    Representation m_rawFile;
};

#endif /* DIRECTORYRESOURCE_H */
