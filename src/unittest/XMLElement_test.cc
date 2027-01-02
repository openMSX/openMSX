#include "catch.hpp"

#include "XMLElement.hh"

#include <string>

using namespace openmsx;

static std::string childNames(const XMLElement& elem)
{
	std::string result;
	for (const auto& child : elem.getChildren()) {
		result += child.getName();
	}
	return result;
}

TEST_CASE("XMLElement: removeChild")
{
	XMLDocument doc;
	auto* root = doc.allocateElement("root");
	root->setFirstChild(doc.allocateElement("a"))
	    ->setNextSibling(doc.allocateElement("b"))
	    ->setNextSibling(doc.allocateElement("c"))
	    ->setNextSibling(doc.allocateElement("b"));
	CHECK(childNames(*root) == "abcb");

	CHECK(!root->removeChild("x")); // no such child
	CHECK(childNames(*root) == "abcb");

	CHECK(root->removeChild("b")); // only the first one
	CHECK(childNames(*root) == "acb");

	CHECK(root->removeChild("a")); // the first child
	CHECK(childNames(*root) == "cb");

	CHECK(root->removeChild("b")); // the last child
	CHECK(childNames(*root) == "c");

	CHECK(root->removeChild("c")); // the only child
	CHECK(childNames(*root).empty());
	CHECK(root->numChildren() == 0);
	CHECK(!root->removeChild("c"));
}
