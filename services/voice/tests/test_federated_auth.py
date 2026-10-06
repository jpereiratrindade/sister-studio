import unittest
import sys
from pathlib import Path
from unittest.mock import patch

from fastapi import HTTPException
from starlette.requests import Request

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app import current_user


def request_with_headers(headers: dict[str, str]) -> Request:
    return Request(
        {
            "type": "http",
            "method": "GET",
            "path": "/api/status",
            "headers": [
                (name.lower().encode("ascii"), value.encode("ascii"))
                for name, value in headers.items()
            ],
        }
    )


class LocalAuthenticationTests(unittest.TestCase):
    @patch.dict("os.environ", {"SISTER_STUDIO_LOCAL_USER_ID": "00000000-0000-4000-8000-000000000007"})
    @patch("app.authdb.ensure_local_user")
    def test_local_workspace_identity_is_materialized(self, ensure_local_user):
        ensure_local_user.return_value = {
            "user_id": "00000000-0000-4000-8000-000000000007",
            "name": "Workspace local",
            "role": "admin",
        }
        request = request_with_headers({})

        actor = current_user(request)

        self.assertEqual(actor["role"], "admin")
        ensure_local_user.assert_called_once_with("00000000-0000-4000-8000-000000000007")

    @patch.dict("os.environ", {}, clear=True)
    @patch("app.authdb.session_user", return_value=None)
    def test_untrusted_forwarded_identity_is_rejected(self, _session_user):
        request = request_with_headers(
            {
                "X-Sister-User-Id": "00000000-0000-4000-8000-000000000007",
                "X-Sister-User-Role": "admin",
            }
        )

        with self.assertRaises(HTTPException) as error:
            current_user(request)

        self.assertEqual(error.exception.status_code, 401)


if __name__ == "__main__":
    unittest.main()
