/**
Copyright (C) 2025  Matthew Kosarek

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/

#include "systemd_helpers.h"

#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

class SystemdHelpersTest : public testing::Test
{
public:
    void SetUp() override
    {
        if (char const* current = std::getenv("XDG_RUNTIME_DIR"))
            original_runtime_dir = current;

        std::string path = std::filesystem::temp_directory_path() / "miracle_systemd_XXXXXX";
        ASSERT_NE(mkdtemp(path.data()), nullptr);
        runtime_dir = path;
        std::filesystem::create_directory(runtime_dir / "systemd");
        setenv("XDG_RUNTIME_DIR", runtime_dir.c_str(), 1);
    }

    void TearDown() override
    {
        if (original_runtime_dir)
            setenv("XDG_RUNTIME_DIR", original_runtime_dir->c_str(), 1);
        else
            unsetenv("XDG_RUNTIME_DIR");

        if (!runtime_dir.empty())
            std::filesystem::remove_all(runtime_dir);
    }

    /// Listens on the socket that the systemd user manager would listen on.
    int listen_on_private_socket() const
    {
        auto const path = (runtime_dir / "systemd" / "private").string();
        sockaddr_un address {};
        address.sun_family = AF_UNIX;
        path.copy(address.sun_path, sizeof(address.sun_path) - 1);

        int const fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        EXPECT_GE(fd, 0);
        EXPECT_EQ(bind(fd, reinterpret_cast<sockaddr const*>(&address), sizeof(address)), 0);
        EXPECT_EQ(listen(fd, 1), 0);
        return fd;
    }

    std::optional<std::string> original_runtime_dir;
    std::filesystem::path runtime_dir;
};

TEST_F(SystemdHelpersTest, SessionIsAvailableWhenManagerIsListening)
{
    int const fd = listen_on_private_socket();
    EXPECT_TRUE(miracle::is_systemd_user_session_available());
    close(fd);
}

TEST_F(SystemdHelpersTest, SessionIsUnavailableWhenSocketDoesNotExist)
{
    EXPECT_FALSE(miracle::is_systemd_user_session_available());
}

TEST_F(SystemdHelpersTest, SessionIsUnavailableWhenSocketIsStale)
{
    close(listen_on_private_socket());
    ASSERT_TRUE(std::filesystem::exists(runtime_dir / "systemd" / "private"));
    EXPECT_FALSE(miracle::is_systemd_user_session_available());
}

TEST_F(SystemdHelpersTest, SessionIsUnavailableWithoutRuntimeDir)
{
    unsetenv("XDG_RUNTIME_DIR");
    EXPECT_FALSE(miracle::is_systemd_user_session_available());
}
