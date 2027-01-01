#include "orders_types.hpp"

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <iostream>

int main() {
	using generated_orders::order;
	using generated_orders::order_priority;
	using generated_orders::order_state;

	auto shipment = boost::json::value_to<order>(
	    boost::json::parse(R"({"state":"in-progress","priority":"next-day","history":[]})"));
	if (shipment.priority == order_priority::next_day && shipment.state == order_state::in_progress) {
		shipment.history.push_back(shipment.state);
		shipment.state = order_state::shipped;
	}
	std::cout << boost::json::serialize(boost::json::value_from(shipment)) << '\n';
}
