/**
Copyright (C) 2026  Matthew Kosarek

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

#include "shutdown_request.h"
#include <gtest/gtest.h>

using namespace miracle;

TEST(ShutdownRequestTest, DefaultsToExit)
{
    ShutdownRequest const request;
    EXPECT_EQ(request.reason(), ShutdownReason::exit);
}

TEST(ShutdownRequestTest, RemembersRestart)
{
    ShutdownRequest request;
    request.request(ShutdownReason::restart);
    EXPECT_EQ(request.reason(), ShutdownReason::restart);
}

TEST(ShutdownRequestTest, OnlyFirstRequestCounts)
{
    ShutdownRequest restart_first;
    restart_first.request(ShutdownReason::restart);
    restart_first.request(ShutdownReason::exit);
    EXPECT_EQ(restart_first.reason(), ShutdownReason::restart);

    ShutdownRequest exit_first;
    exit_first.request(ShutdownReason::exit);
    exit_first.request(ShutdownReason::restart);
    EXPECT_EQ(exit_first.reason(), ShutdownReason::exit);
}
