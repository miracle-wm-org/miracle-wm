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
#include "mock_output.h"
#include "mock_output_factory.h"
#include "output_manager.h"
#include "stub_configuration.h"
#include "stub_output_reassignment_scheduler.h"
#include "workspace_manager.h"
#include "workspace_observer.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <mir/geometry/rectangle.h>
#include <mir/time/alarm.h>

using namespace miracle;

class OutputManagerTest : public testing::Test
{
};

TEST(OutputManagerTest, CreateOutputSuccess)
{
    // Arrange
    auto mock_factory = std::make_unique<test::MockOutputFactory>();
    auto mock_output = new test::MockOutput(); // Will be owned by unique_ptr

    EXPECT_CALL(*mock_factory, create("Output1", 1, mir::geometry::Rectangle {
                                                        { 0,    0    },
                                                        { 1920, 1080 }
    }))
        .WillOnce(testing::Return(std::shared_ptr<AbstractOutput>(mock_output))); // Mock return value

    static const std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
    ON_CALL(*mock_output, get_workspaces).WillByDefault(::testing::Return(empty_workspaces));

    auto workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    auto config = std::make_shared<test::StubConfiguration>();
    auto manager = std::make_shared<OutputManager>(std::move(mock_factory), std::make_unique<test::StubOutputReassignmentScheduler>());
    auto workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, manager);

    // Act
    auto const created_output = manager->create("Output1", 1, {
                                                                  { 0,    0    },
                                                                  { 1920, 1080 }
    },
        *workspace_manager);

    // Assert
    EXPECT_EQ(created_output.get(), mock_output);
    ASSERT_EQ(manager->outputs().size(), 1);
    EXPECT_EQ(manager->outputs()[0].get(), mock_output);
}

TEST(OutputManagerTest, UpdateOutputArea)
{
    // Arrange
    auto mock_factory = std::make_unique<test::MockOutputFactory>();
    auto mock_output = new test::MockOutput(); // Will be owned by unique_ptr

    EXPECT_CALL(*mock_factory, create("Output1", 1, mir::geometry::Rectangle {
                                                        { 0,    0    },
                                                        { 1920, 1080 }
    }))
        .WillOnce(testing::Return(std::shared_ptr<AbstractOutput>(mock_output)));

    ON_CALL(*mock_output, id())
        .WillByDefault(testing::Return(1));
    EXPECT_CALL(*mock_output, update_area(mir::geometry::Rectangle {
                                  { 0,    0   },
                                  { 1280, 720 }
    }));

    static const std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
    ON_CALL(*mock_output, get_workspaces).WillByDefault(::testing::Return(empty_workspaces));

    auto workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    auto config = std::make_shared<test::StubConfiguration>();
    auto manager = std::make_shared<OutputManager>(std::move(mock_factory), std::make_unique<test::StubOutputReassignmentScheduler>());
    auto workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, manager);

    // Create output
    manager->create("Output1", 1, {
                                      { 0,    0    },
                                      { 1920, 1080 }
    },
        *workspace_manager);

    // Act
    manager->update(1, {
                           { 0,    0   },
                           { 1280, 720 }
    });
}

TEST(OutputManagerTest, RemoveOutput)
{
    // Arrange
    auto mock_factory = std::make_unique<test::MockOutputFactory>();
    auto mock_output = new test::MockOutput(); // Will be owned by unique_ptr

    EXPECT_CALL(*mock_factory, create("Output1", 1, mir::geometry::Rectangle {
                                                        { 0,    0    },
                                                        { 1920, 1080 }
    }))
        .WillOnce(testing::Return(std::shared_ptr<AbstractOutput>(mock_output)));

    static const std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
    ON_CALL(*mock_output, get_workspaces).WillByDefault(::testing::Return(empty_workspaces));

    ON_CALL(*mock_output, id())
        .WillByDefault(testing::Return(1));

    EXPECT_CALL(*mock_output, set_defunct());

    auto workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    auto config = std::make_shared<test::StubConfiguration>();
    auto manager = std::make_shared<OutputManager>(std::move(mock_factory), std::make_unique<test::StubOutputReassignmentScheduler>());
    auto workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, manager);

    // Create output
    manager->create("Output1", 1, {
                                      { 0,    0    },
                                      { 1920, 1080 }
    },
        *workspace_manager);
    ASSERT_EQ(manager->outputs().size(), 1);

    // Act
    bool removed = manager->remove(1, *workspace_manager);

    // Assert
    EXPECT_TRUE(removed);
    EXPECT_EQ(manager->outputs().size(), 1);
}

TEST(OutputManagerTest, FocusAndUnfocus)
{
    // Arrange
    auto mock_factory = std::make_unique<test::MockOutputFactory>();
    auto mock_output = new test::MockOutput(); // Will be owned by unique_ptr

    EXPECT_CALL(*mock_factory, create("Output1", 1, mir::geometry::Rectangle {
                                                        { 0,    0    },
                                                        { 1920, 1080 }
    }))
        .WillOnce(testing::Return(std::shared_ptr<AbstractOutput>(mock_output)));
    ON_CALL(*mock_output, id())
        .WillByDefault(testing::Return(1));

    static const std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
    ON_CALL(*mock_output, get_workspaces).WillByDefault(::testing::Return(empty_workspaces));

    auto workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    auto config = std::make_shared<test::StubConfiguration>();
    auto manager = std::make_shared<OutputManager>(std::move(mock_factory), std::make_unique<test::StubOutputReassignmentScheduler>());
    auto workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, manager);

    // Create output
    manager->create("Output1", 1, {
                                      { 0,    0    },
                                      { 1920, 1080 }
    },
        *workspace_manager);

    // Act
    bool focused = manager->focus(1);
    auto const focused_output = manager->focused();

    // Assert
    EXPECT_TRUE(focused);
    EXPECT_EQ(focused_output.get(), mock_output);

    // Act: Unfocus
    bool unfocused = manager->unfocus(1);
    auto const after_unfocus = manager->focused();

    // Assert
    EXPECT_TRUE(unfocused);
    EXPECT_EQ(after_unfocus, nullptr);
}

TEST(OutputManagerTest, RemoveFocusedOutput)
{
    // Arrange
    auto mock_factory = std::make_unique<test::MockOutputFactory>();
    auto mock_output = new test::MockOutput(); // Will be owned by unique_ptr

    EXPECT_CALL(*mock_factory, create("Output1", 1, mir::geometry::Rectangle {
                                                        { 0,    0    },
                                                        { 1920, 1080 }
    }))
        .WillOnce(testing::Return(std::shared_ptr<AbstractOutput>(mock_output)));
    ON_CALL(*mock_output, id())
        .WillByDefault(testing::Return(1));

    static const std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
    ON_CALL(*mock_output, get_workspaces).WillByDefault(::testing::Return(empty_workspaces));

    auto workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    auto config = std::make_shared<test::StubConfiguration>();
    auto manager = std::make_shared<OutputManager>(std::move(mock_factory), std::make_unique<test::StubOutputReassignmentScheduler>());
    auto workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, manager);

    // Create and focus output
    manager->create("Output1", 1, {
                                      { 0,    0    },
                                      { 1920, 1080 }
    },
        *workspace_manager);
    manager->focus(1);
    ASSERT_EQ(manager->focused().get(), mock_output);

    // Act: Remove focused output
    bool removed = manager->remove(1, *workspace_manager);
    auto const focused_output = manager->focused();

    // Assert
    EXPECT_TRUE(removed);
    EXPECT_EQ(focused_output, nullptr);
    EXPECT_TRUE(manager->outputs().size() == 1);
}

namespace
{
mir::geometry::Rectangle const area_a {
    { 0,    0    },
    { 1920, 1080 }
};
mir::geometry::Rectangle const area_b {
    { 1920, 0    },
    { 1920, 1080 }
};
mir::geometry::Rectangle const area_c {
    { 0,    0    },
    { 2560, 1440 }
};

class FakeAlarm;

/// Tracks every alarm that is alive so that tests can fire them by hand.
struct FakeAlarmRegistry
{
    std::vector<FakeAlarm*> alarms;
};

class FakeAlarm : public mir::time::Alarm
{
public:
    FakeAlarm(std::function<void()> callback, std::shared_ptr<FakeAlarmRegistry> registry) :
        callback { std::move(callback) },
        registry { std::move(registry) }
    {
        this->registry->alarms.push_back(this);
    }

    ~FakeAlarm() override
    {
        std::erase(registry->alarms, this);
    }

    bool cancel() override
    {
        if (state_ == pending)
            state_ = cancelled;
        return state_ == cancelled;
    }

    [[nodiscard]] State state() const override { return state_; }

    bool reschedule_in(std::chrono::milliseconds in) override
    {
        bool const superseded = state_ == pending;
        state_ = pending;
        delay = in;
        return superseded;
    }

    bool reschedule_for(mir::time::Timestamp) override
    {
        bool const superseded = state_ == pending;
        state_ = pending;
        return superseded;
    }

    void fire()
    {
        ASSERT_EQ(state_, pending);
        state_ = triggered;

        // The callback may destroy this alarm, so don't run it out of a member.
        auto const to_call = callback;
        to_call();
    }

    std::chrono::milliseconds delay { 0 };

private:
    std::function<void()> callback;
    std::shared_ptr<FakeAlarmRegistry> registry;
    State state_ = cancelled;
};

class FakeOutputReassignmentScheduler : public OutputReassignmentScheduler
{
public:
    FakeOutputReassignmentScheduler(std::chrono::milliseconds grace, std::shared_ptr<FakeAlarmRegistry> registry) :
        grace { grace },
        registry { std::move(registry) }
    {
    }

    [[nodiscard]] std::chrono::milliseconds grace_period() const override { return grace; }

    std::unique_ptr<mir::time::Alarm> create_alarm(std::function<void()> const& callback) override
    {
        return std::make_unique<FakeAlarm>(callback, registry);
    }

private:
    std::chrono::milliseconds grace;
    std::shared_ptr<FakeAlarmRegistry> registry;
};

/// A mock output whose name, id and defunct state behave like the real thing.
class TrackedOutput : public test::MockOutput
{
public:
    TrackedOutput(std::string const& initial_name, int initial_id) :
        name_ { initial_name },
        id_ { initial_id }
    {
        ON_CALL(*this, name()).WillByDefault(testing::ReturnRef(name_));
        ON_CALL(*this, id()).WillByDefault(testing::ReturnPointee(&id_));
        ON_CALL(*this, is_defunct()).WillByDefault(testing::ReturnPointee(&defunct_));
        ON_CALL(*this, set_defunct()).WillByDefault(testing::Assign(&defunct_, true));
        ON_CALL(*this, unset_defunct()).WillByDefault(testing::Assign(&defunct_, false));
        ON_CALL(*this, set_info(testing::_, testing::_)).WillByDefault([this](int next_id, std::string next_name)
        {
            id_ = next_id;
            name_ = std::move(next_name);
        });
        ON_CALL(*this, get_workspaces()).WillByDefault(testing::Return(std::vector<std::shared_ptr<AbstractWorkspace>> {}));
    }

private:
    std::string name_;
    int id_;
    bool defunct_ = false;
};

class OutputManagerGracePeriodTest : public testing::Test
{
public:
    void make_manager(std::chrono::milliseconds grace)
    {
        auto factory = std::make_unique<testing::NiceMock<test::MockOutputFactory>>();
        ON_CALL(*factory, create(testing::_, testing::_, testing::_))
            .WillByDefault([this](std::string name, int id, mir::geometry::Rectangle) -> std::shared_ptr<AbstractOutput>
        {
            auto output = std::make_shared<testing::NiceMock<TrackedOutput>>(name, id);
            created.push_back(output);
            return output;
        });
        factory_ptr = factory.get();
        manager = std::make_shared<OutputManager>(
            std::move(factory),
            std::make_unique<FakeOutputReassignmentScheduler>(grace, alarms));
        workspace_manager = std::make_shared<WorkspaceManager>(
            std::make_shared<WorkspaceObserverRegistrar>(),
            std::make_shared<test::StubConfiguration>(),
            manager);
    }

    std::shared_ptr<AbstractOutput> create(std::string const& name, int id, mir::geometry::Rectangle const& area)
    {
        return manager->create(name, id, area, *workspace_manager);
    }

    std::shared_ptr<FakeAlarmRegistry> alarms = std::make_shared<FakeAlarmRegistry>();
    std::vector<std::shared_ptr<TrackedOutput>> created;
    test::MockOutputFactory* factory_ptr = nullptr;
    std::shared_ptr<OutputManager> manager;
    std::shared_ptr<WorkspaceManager> workspace_manager;
};
}

TEST_F(OutputManagerGracePeriodTest, disconnected_output_is_held_until_grace_period_elapses)
{
    make_manager(std::chrono::milliseconds(3000));
    auto const a = create("A", 1, area_a);
    auto const b = create("B", 2, area_b);

    ASSERT_TRUE(manager->remove(2, *workspace_manager));

    EXPECT_THAT(manager->outputs(), testing::ElementsAre(a));
    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(a, b));
    EXPECT_TRUE(b->is_defunct());
    ASSERT_EQ(alarms->alarms.size(), 1u);
    EXPECT_EQ(alarms->alarms[0]->delay, std::chrono::milliseconds(3000));

    alarms->alarms[0]->fire();

    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(a));
    EXPECT_TRUE(alarms->alarms.empty());
}

TEST_F(OutputManagerGracePeriodTest, output_that_reconnects_within_grace_period_is_restored)
{
    make_manager(std::chrono::milliseconds(3000));
    auto const a = create("A", 1, area_a);
    auto const b = create("B", 2, area_b);
    ASSERT_TRUE(manager->remove(2, *workspace_manager));

    EXPECT_CALL(*factory_ptr, create(testing::_, testing::_, testing::_)).Times(0);
    EXPECT_CALL(*created[1], update_area(area_b));
    auto const restored = create("B", 7, area_b);

    EXPECT_EQ(restored, b);
    EXPECT_EQ(restored->id(), 7);
    EXPECT_FALSE(restored->is_defunct());
    EXPECT_THAT(manager->outputs(), testing::ElementsAre(a, b));
    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(a, b));
    EXPECT_TRUE(alarms->alarms.empty());
}

TEST_F(OutputManagerGracePeriodTest, waking_with_a_different_output_first_holds_the_other_outputs)
{
    make_manager(std::chrono::milliseconds(3000));
    auto const a = create("A", 1, area_a);
    auto const b = create("B", 2, area_b);

    // Going to sleep: every output disconnects.
    ASSERT_TRUE(manager->remove(2, *workspace_manager));
    ASSERT_TRUE(manager->remove(1, *workspace_manager));
    EXPECT_THAT(manager->outputs(), testing::ElementsAre(a));
    EXPECT_TRUE(a->is_defunct());

    // B's grace period elapses while asleep. With nowhere to go, it keeps waiting.
    ASSERT_EQ(alarms->alarms.size(), 1u);
    alarms->alarms[0]->fire();
    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(a, b));

    // Waking up: B comes back first. A must not hand its workspaces to B.
    auto const restored_b = create("B", 2, area_b);
    EXPECT_EQ(restored_b, b);
    EXPECT_THAT(manager->outputs(), testing::ElementsAre(b));
    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(b, a));
    EXPECT_TRUE(a->is_defunct());
    EXPECT_FALSE(b->is_defunct());

    // Then A comes back and takes its workspaces back.
    auto const restored_a = create("A", 1, area_a);
    EXPECT_EQ(restored_a, a);
    EXPECT_THAT(manager->outputs(), testing::ElementsAre(b, a));
    EXPECT_FALSE(a->is_defunct());
    EXPECT_TRUE(alarms->alarms.empty());
}

TEST_F(OutputManagerGracePeriodTest, new_output_starts_the_grace_period_of_outputs_that_had_nowhere_to_go)
{
    make_manager(std::chrono::milliseconds(3000));
    create("A", 1, area_a);
    auto const b = create("B", 2, area_b);
    ASSERT_TRUE(manager->remove(2, *workspace_manager));
    ASSERT_TRUE(manager->remove(1, *workspace_manager));
    ASSERT_EQ(alarms->alarms.size(), 1u);
    alarms->alarms[0]->fire();

    // A brand new output arrives instead. Both A and B wait for the grace period.
    auto const c = create("C", 3, area_c);
    EXPECT_THAT(manager->outputs(), testing::ElementsAre(c));
    ASSERT_EQ(alarms->alarms.size(), 2u);
    for (auto const* alarm : alarms->alarms)
        EXPECT_EQ(alarm->state(), mir::time::Alarm::pending);

    while (!alarms->alarms.empty())
        alarms->alarms.front()->fire();

    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(c));
}

TEST_F(OutputManagerGracePeriodTest, zero_grace_period_reassigns_immediately)
{
    make_manager(std::chrono::milliseconds(0));
    auto const a = create("A", 1, area_a);
    create("B", 2, area_b);

    ASSERT_TRUE(manager->remove(2, *workspace_manager));

    EXPECT_THAT(manager->outputs_including_disconnected(), testing::ElementsAre(a));
    EXPECT_TRUE(alarms->alarms.empty());
}

TEST_F(OutputManagerGracePeriodTest, removing_focused_output_focuses_the_next_one)
{
    make_manager(std::chrono::milliseconds(3000));
    auto const a = create("A", 1, area_a);
    create("B", 2, area_b);
    manager->focus(2);

    ASSERT_TRUE(manager->remove(2, *workspace_manager));

    EXPECT_EQ(manager->focused(), a);
}
