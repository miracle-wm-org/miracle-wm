import threading
import time

import pytest
from i3ipc import Connection, Event

# Keep this in sync with src/shutdown_request.h.
RESTART_EXIT_CODE = 75


class TestRestart:
    @pytest.mark.parametrize("command, change, exit_code", [
        ("restart", "restart", RESTART_EXIT_CODE),
        ("exit", "exit", 0),
    ])
    def test_reason_and_exit_code(self, server, command, change, exit_code):
        changes = []

        def wait_on_shutdown():
            connection = Connection(server.ipc)
            connection.on(Event.SHUTDOWN, lambda _, event: changes.append(event.change))
            try:
                connection.main()
            except Exception as e:
                print(f"Encountered error: {e}")

        thread = threading.Thread(target=wait_on_shutdown, daemon=True)
        thread.start()
        time.sleep(1)  # Ensure that the subscription goes through first

        Connection(server.ipc).command(command)
        assert server.process.wait(timeout=30) == exit_code
        thread.join(timeout=5)
        assert changes == [change]
