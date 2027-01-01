#include <gtest/gtest.h>

#include <condition_variable>

#include "LocalServer.hpp"
#include "treemd/core/WebPicture.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;
using treemd::test::Server;
using namespace std::string_literals;

namespace
{
    const std::string PNG = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\x01\x88\0\0\0\x20\x08\x06\0\0\0"s;
    std::string answer(const std::string& status, const std::string& headers, const std::string& body) { return "HTTP/1.1 " + status + "\r\n" + headers + "connection: close\r\n\r\n" + body; }
    http::Answer page(const std::string& body, long status = 200) { return {status, body, {}, 0}; }
    const std::atomic<bool> GO = false;
}

TEST(WebPicture, TheNameOfTheFileComesFromTheAddress)
{
    using picture::Format;
    EXPECT_EQ(web::fileNameOf("https://a.org/x/Photo%20one.jpg?itok=6", Format::Png), "Photo one.png");
    EXPECT_EQ(web::fileNameOf("https://a.org/x/v1.2", Format::WebP), "v1.2.webp");
    EXPECT_EQ(web::fileNameOf("https://a.org/", Format::Svg), "picture.svg");
    EXPECT_EQ(web::fileNameOf("https://a.org", Format::Svg), "picture.svg");
    EXPECT_EQ(web::fileNameOf("https://a.org/..%2F..%2Fa%5D%5D%7C%0Ab", Format::Gif), "a----b.gif");
    EXPECT_EQ(web::fileNameOf("https://a.org/..", Format::Gif), "picture.gif");
    EXPECT_LE(web::fileNameOf("https://a.org/" + std::string(500, 'a'), Format::Jpeg).size(), 84u);
}

TEST(WebPicture, AddressesOfTheWeb)
{
    for (const char* good : {"https://a.org/x.png", "HTTP://a.org", "https://a.org/x?y=z"})
        EXPECT_TRUE(web::isAddress(good)) << good;
    for (const char* wrong : {"", "https://", "http://", "ftp://a.org/x.png", "file:///etc/passwd", "attachment:x.png", "x.png", "//a.org/x.png", "data:image/png;base64,AA"})
        EXPECT_FALSE(web::isAddress(wrong)) << wrong;
    EXPECT_EQ(web::encoded("https://a.org/a%20b?c=d&e#f"), "https://a.org/a%20b?c=d&e#f");
    EXPECT_EQ(web::encoded("https://a.org/a b/\u017E\n"), "https://a.org/a%20b/%C5%BE%0A");
}

TEST(WebPicture, TheSizeIsReadFromTheFile)
{
    const auto size = [](const std::string& bytes) {
        const auto found = picture::sizeOf(bytes);
        return found ? std::to_string(found->width) + "x" + std::to_string(found->height) : std::string("-");
    };
    EXPECT_EQ(size(PNG), "392x32");
    EXPECT_EQ(size("GIF89a\x10\x01\x05\0"s), "272x5");
    EXPECT_EQ(size("BM"s + std::string(12, '\0') + "\x28\0\0\0\x07\0\0\0\xFE\xFF\xFF\xFF"s), "7x2");
    EXPECT_EQ(size("\xFF\xD8\xFF\xE0\0\x04"s + "ab" + "\xFF\xC2\0\x0B\x08\x01\0\x02\0\x03"s), "512x256");
    for (const std::string& wrong : {""s, "GIF89a"s, "<svg xmlns=\"http://www.w3.org/2000/svg\"/>"s, "RIFF\0\0\0\0WEBPVP8 "s, "<!DOCTYPE html><html></html>"s, "\xFF\xD8\xFF"s, "\xFF\xD8\xFF\xE0\0\0"s + std::string(20, '\0'),
                                     "\xFF\xD8\xFF\xE0\xFF\xFF"s + std::string(20, 'x')})
        EXPECT_EQ(size(wrong), "-");
    // Every beginning of a file is looked at without a step beyond its end.
    for (const std::string& whole : {PNG, "\xFF\xD8\xFF\xE0\0\x04"s + "ab" + "\xFF\xC2\0\x0B\x08\x01\0\x02\0\x03"s})
        for (std::size_t length = 0; length < whole.size(); ++length)
            (void)picture::sizeOf(std::string(whole.data(), length));
}

TEST(WebPicture, OnlyWhatCanBeShownIsTaken)
{
    EXPECT_EQ(web::read(page(PNG)).bytes, PNG);
    EXPECT_NE(web::read(page(PNG, 404)).error.find("404"), std::string::npos);
    EXPECT_NE(web::read(page("<html>")).error.find("PNG"), std::string::npos);
    EXPECT_EQ(web::read({0, "", "no net"}).error, "no net");
    std::string huge = PNG;
    huge[17] = huge[21] = '\x01'; // 65928 x 65568 in a file of a few bytes
    EXPECT_EQ(web::read(page(huge)).error, "It is too large.");
    EXPECT_TRUE(web::read(page(huge)).bytes.empty());
}

TEST(WebPicture, ComesFromAServer)
{
    Server server({answer("302 Found", "location: /other\r\n", ""), answer("200 OK", "content-type: image/jpeg\r\n", PNG), answer("200 OK", "", std::string(5000, 'x')), answer("302 Found", "location: file:///etc/passwd\r\n", "")});
    std::mutex mutex;
    std::condition_variable came;
    std::optional<web::Loaded> loaded;
    const auto job = web::load(server.url() + "?a b", [](std::function<void()> action) { action(); }, [&](const web::Loaded& result) {
        const std::lock_guard lock(mutex);
        loaded = result;
        came.notify_all();
    });
    {
        std::unique_lock lock(mutex);
        ASSERT_TRUE(came.wait_for(lock, std::chrono::seconds(20), [&] { return loaded.has_value(); }));
    }
    EXPECT_EQ(loaded->error, "");
    EXPECT_EQ(loaded->bytes, PNG) << "whatever the server says it is";
    const auto requests = server.requests();
    ASSERT_EQ(requests.size(), 2u);
    EXPECT_NE(requests[0].find("?a%20b "), std::string::npos);
    EXPECT_EQ(foldCase(requests[0]).find("referer"), std::string::npos);
    EXPECT_EQ(foldCase(requests[0]).find("cookie"), std::string::npos);

    EXPECT_EQ(http::ask({.address = server.url(), .headers = {}, .encryptedOnly = false, .most = 1000}, GO).error, "The answer is too long.");
    const auto elsewhere = http::ask({.address = server.url(), .headers = {}, .encryptedOnly = false}, GO);
    EXPECT_FALSE(elsewhere.error.empty()) << "a server cannot lead to a file of this computer";
    EXPECT_TRUE(elsewhere.body.empty());
    EXPECT_FALSE(http::ask({.address = server.url(), .headers = {}}, GO).error.empty()) << "http where only https is wanted";
}
