# Upload a user with HTTP/1.1 Expect

From the repository root, start the users example.

```sh
cmake --build build --target users_resource_example
./build/examples/users_resource_example
```

In another terminal, ask Warp to acknowledge the headers before curl uploads the JSON body.

```sh
curl --http1.1 -i 'http://127.0.0.1:8080/users/123?name=Bob' \
  -H 'Expect: 100-continue' -H 'x-trace-id: example' \
  --json '{"name":"Ada"}'
```

Expect `100 Continue` followed by `201 Created`. The server handles the handshake before
calling the resource. Replacing `100-continue` with `unsupported` returns `417 Expectation Failed`.

Append `&verbose=true` to the URL to include the submitted user in the response.
The [users API](users_api.yaml) uses the same `User` schema for the request body
and the optional `user` field in the response.

```json
{"id":42,"active":true,"user":{"name":"Ada"}}
```
