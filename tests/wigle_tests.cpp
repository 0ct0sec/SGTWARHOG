#include "sync/wigle_contract.hpp"
#include <cassert>
#include <iostream>
#include <limits>

using namespace warhog::wigle;
int main() {
    const std::string good = R"({"success":true,"results":{"transids":[{"file":"survey.csv","size":100,"transId":"123-ab_CD"}]}})";
    auto receipt = uploadReceipt(200, true, good);
    assert(receipt.result == Result::Accepted && receipt.transaction == "123-ab_CD");
    assert(uploadReceipt(200, false, good).result == Result::Unknown);
    assert(uploadReceipt(500, true, good).result == Result::Unknown);
    assert(uploadReceipt(408, true, good).result == Result::Unknown);
    assert(uploadReceipt(429, true, "").result == Result::Rejected);
    assert(uploadReceipt(401, true, "").result == Result::Rejected);
    assert(uploadReceipt(200, true, R"({"success":false})").result == Result::Rejected);
    assert(uploadReceipt(200, true, R"({"success":"true"})").result == Result::Unknown);
    assert(uploadReceipt(200, true, R"({"success":true,"results":{"transids":[]}})").result == Result::Unknown);
    assert(uploadReceipt(200, true, R"({"success":true,"success":false,"results":{"transids":[{"transId":"abc"}]}})").result == Result::Unknown);
    assert(uploadReceipt(200, true, R"({"success":true,"results":{"transids":[{"transId":"abc","transId":"def"}]}})").result == Result::Unknown);
    assert(uploadReceipt(200, true, R"({"success":true,"results":{"transids":[{"transId":"abc"},{"transId":"def"}]}})").result == Result::Unknown);
    assert(uploadReceipt(200, true, R"({"success":true,"results":{"transids":[{"transId":"abc\u0000def"}]}})").result == Result::Unknown);
    assert(uploadReceipt(200, true, "<html>success</html>").result == Result::Unknown);
    assert(uploadReceipt(200, true, good + "garbage").result == Result::Unknown);
    assert(uploadReceipt(200, true, good + std::string("\0garbage", 8)).result == Result::Unknown);
    assert(uploadReceipt(200, true, good + " \n").result == Result::Accepted);
    assert(!validTransaction("a/b") && !validTransaction("a\nb"));
    assert(!validTransaction("-"));
    assert(uploadReceipt(200, true, R"({"success":true,"results":{"transids":[{"transId":"-"}]}})").result == Result::Unknown);
    assert(!validTransaction(std::string(91, 'a').c_str()));

    cJSON* doc = parse(R"({"success":true,"results":[{"transid":"abc","status":"D"},{"transid":"other","status":"E"}]})");
    assert(doc && terminalState(doc, "abc") == 'D' && terminalState(doc, "other") == 'E');
    assert(terminalState(doc, "missing") == 0);
    cJSON_Delete(doc);
    doc = parse(R"({"success":true,"results":[{"transid":"abc","status":"D"},{"transid":"abc","status":"E"}]})");
    assert(doc && terminalState(doc, "abc") == 0);
    cJSON_Delete(doc);
    doc = parse(R"({"success":true,"results":[{"transid":"abc","transid":"other","status":"E"},{"transid":"abc","status":"D"}]})");
    assert(doc && terminalState(doc, "abc") == 0);
    cJSON_Delete(doc);
    doc = parse(R"({"success":true,"results":[{"transid":"abc","status":"D","status":"E"}]})");
    assert(doc && terminalState(doc, "abc") == 0);
    cJSON_Delete(doc);
    doc = parse(R"({"success":false,"results":[{"transid":"abc","status":"D"}]})");
    assert(doc && terminalState(doc, "abc") == 0);
    cJSON_Delete(doc);
    doc = parse(R"({"success":true,"results":[{"transid":"abc","status":"W"}]})");
    assert(doc && terminalState(doc, "abc") == 0);
    cJSON_Delete(doc);

    unsigned number = 99;
    for (double invalid : {-1.0, 1.5, 101.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        cJSON* value = cJSON_CreateNumber(invalid);
        assert(!warhog::json::unsignedInteger(value, 5, 100, number) && number == 99);
        cJSON_Delete(value);
    }
    cJSON* value = cJSON_CreateNumber(75);
    assert(warhog::json::unsignedInteger(value, 5, 100, number) && number == 75);
    cJSON_Delete(value);
    std::cout << "WiGLE receipts: complete JSON, ambiguity, processing identity, numeric bounds passed\n";
}
