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

# Update an order with generated enums

Run the [orders example](orders_example.cpp) from the checkout root with the
[Linux development service](../../docs/linux.md) running.

```sh
docker compose exec -T dev cmake --build /build/no-db --target orders_example
docker compose exec -T dev /build/no-db/examples/orders_example
```

CMake generates the model from [orders_api.yaml](orders_api.yaml). The example
reads a next-day order, records its previous state and marks it shipped.
The JSON keeps the original wire spelling of `order_state::in_progress`.

```json
{"state":"shipped","priority":"next-day","history":["in-progress"]}
```

See the [generated types](generated/orders_types.hpp) and
[enum rules](../../docs/codegen.md#generated-enums).
