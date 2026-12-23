//
//  xml.hpp
//  A small pugixml-backed XML DOM/writer for the game.
//

#ifndef OBOE_XML_HPP
#define OBOE_XML_HPP

#include <pugixml.hpp>

#include <cstddef>
#include <fstream>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tools/stringutil.hpp"

namespace xml {

class Document;
class Node;
class Element;
class Text;
class Comment;
class Declaration;
class Attribute;
struct Impl;
template<typename T> class Iterator;

class Exception : public std::runtime_error {
public:
	explicit Exception(const std::string& details) : std::runtime_error(details) {}
};

// Node type constants used by the dialog and scenario parsers.
enum NodeType {
	DOCUMENT,
	ELEMENT,
	COMMENT,
	UNKNOWN,
	TEXT,
	DECLARATION,
};

class Base {
	static inline bool condense_ws = true;
public:
	static void SetCondenseWhiteSpace(bool condense) { condense_ws = condense; }
	static bool IsWhiteSpaceCondensed() { return condense_ws; }
};

namespace detail {
inline void parse_value(const std::string& text, std::string* out) {
	*out = text;
}

template<typename T>
void parse_value(const std::string& text, T* out) {
	try {
		*out = util::lexical_cast<T>(text);
	} catch(const util::bad_lexical_cast& e) {
		throw Exception(e.what());
	}
}
} // namespace detail

struct Impl {
	pugi::xml_document doc;
	std::string name;
	std::string source;
	Document* owner = nullptr;
	mutable std::unordered_map<const void*, std::unique_ptr<Node>> nodes;
	mutable std::unordered_map<const void*, std::unique_ptr<Attribute>> attributes;

	Node* wrap(const std::shared_ptr<Impl>& self, pugi::xml_node node) const;
	Attribute* wrap_attribute(const std::shared_ptr<Impl>& self, pugi::xml_attribute attr, pugi::xml_node parent) const;
	void clear_cache();
	std::pair<int, int> row_col(ptrdiff_t offset) const;
};

class Node {
protected:
	std::shared_ptr<Impl> impl_;
	pugi::xml_node node_;

	Node(std::shared_ptr<Impl> impl, pugi::xml_node node)
		: impl_(std::move(impl)), node_(node) {}

public:
	virtual ~Node() = default;
	Node(Node&&) noexcept = default;
	Node& operator=(Node&&) noexcept = default;
	Node(const Node&) = default;
	Node& operator=(const Node&) = default;

	int Type() const;
	std::string Value() const;

	template<typename T>
	void GetValue(T* out) const {
		detail::parse_value(Value(), out);
	}

	Node* FirstChild(bool throwIfNoChildren = true) const;
	Node* FirstChild(const std::string& value, bool throwIfNoChildren = true) const;
	Node* FirstChild(const char* value, bool throwIfNoChildren = true) const {
		return FirstChild(std::string(value), throwIfNoChildren);
	}
	Node* LastChild(bool throwIfNoChildren = true) const;
	Node* NextSibling(bool throwIfNoSiblings = true) const;
	Node* NextSibling(const std::string& value, bool throwIfNoSiblings = true) const;
	Node* NextSibling(const char* value, bool throwIfNoSiblings = true) const {
		return NextSibling(std::string(value), throwIfNoSiblings);
	}

	Element* FirstChildElement(bool throwIfNoChildren = true) const;
	Element* FirstChildElement(const std::string& value, bool throwIfNoChildren = true) const;
	Element* FirstChildElement(const char* value, bool throwIfNoChildren = true) const {
		return FirstChildElement(std::string(value), throwIfNoChildren);
	}
	Element* NextSiblingElement(bool throwIfNoSiblings = true) const;
	Element* NextSiblingElement(const std::string& value, bool throwIfNoSiblings = true) const;
	Element* NextSiblingElement(const char* value, bool throwIfNoSiblings = true) const {
		return NextSiblingElement(std::string(value), throwIfNoSiblings);
	}

	Document* GetDocument(bool throwIfNoDocument = true) const;
	Element* ToElement() const;
	Text* ToText() const;
	Comment* ToComment() const;
	Declaration* ToDeclaration() const;

	bool NoChildren() const { return !node_.first_child(); }
	int Row() const;
	int Column() const;

	Node* InsertEndChild(const Node& addThis);
	Node* LinkEndChild(Node* childNode);
	Element* AppendElement(const std::string& name);

	virtual pugi::xml_node copy_into(pugi::xml_node parent) const;
	pugi::xml_node native() const { return node_; }

	// Iterator support. These are public because the iterator is a small
	// standalone helper, not a friend of the whole hierarchy.
	std::vector<Node*> children() const;
	std::vector<Element*> child_elements() const;

protected:
	friend struct Impl;
	friend class Iterator<Node>;
	friend class Iterator<Element>;
	friend class Iterator<Attribute>;
};

class Element : public Node {
public:
	explicit Element(const std::string& name);

	// Attribute helpers
	bool HasAttribute(const std::string& name) const;
	std::string GetAttribute(const std::string& name) const;

	template<typename T>
	void GetAttribute(const std::string& name, T* out) const {
		detail::parse_value(GetAttribute(name), out);
	}

	template<typename T, typename D>
	void GetAttributeOrDefault(const std::string& name, T* out, const D& def) const {
		auto attr = node_.attribute(name.c_str());
		if(attr) detail::parse_value(attr.value(), out);
		else detail::parse_value(util::to_string(def), out);
	}

	template<typename T>
	void SetAttribute(const std::string& name, const T& value) {
		node_.append_attribute(name.c_str()).set_value(util::to_string(value).c_str());
	}

	std::string GetText(bool throwIfNotFound = true) const;
	std::string GetTextOrDefault(const std::string& defaultValue) const;

	template<typename T>
	void GetText(T* value, bool throwIfNotFound = true) const {
		auto text = GetText(throwIfNotFound);
		if(!throwIfNotFound && text.empty()) return;
		detail::parse_value(text, value);
	}

	template<typename T, typename D>
	void GetTextOrDefault(T* value, const D& defaultValue) const {
		auto text_node = node_.first_child();
		if(!text_node || (text_node.type() != pugi::node_pcdata && text_node.type() != pugi::node_cdata)) {
			detail::parse_value(util::to_string(defaultValue), value);
			return;
		}
		std::string text = text_node.value();
		if(Base::IsWhiteSpaceCondensed() && text_node.type() == pugi::node_pcdata)
			text = util::condense_whitespace(text);
		detail::parse_value(text, value);
	}

	std::vector<Attribute*> attributes() const;
	bool is_element() const { return node_.type() == pugi::node_element; }

private:
	friend struct Impl;
	Element(std::shared_ptr<Impl> impl, pugi::xml_node node)
		: Node(std::move(impl), node) {}
};

class Text : public Node {
	bool cdata_ = false;
public:
	explicit Text(const std::string& text);
	void SetCDATA(bool cdata) { cdata_ = cdata; }
	pugi::xml_node copy_into(pugi::xml_node parent) const override;

private:
	friend struct Impl;
	Text(std::shared_ptr<Impl> impl, pugi::xml_node node)
		: Node(std::move(impl), node), cdata_(node.type() == pugi::node_cdata) {}
};

class Comment : public Node {
public:
	explicit Comment(const std::string& text);
	pugi::xml_node copy_into(pugi::xml_node parent) const override;

private:
	friend struct Impl;
	Comment(std::shared_ptr<Impl> impl, pugi::xml_node node)
		: Node(std::move(impl), node) {}
};

class Declaration : public Node {
public:
	Declaration(const std::string& version, const std::string& encoding, const std::string& standalone);
	pugi::xml_node copy_into(pugi::xml_node parent) const override;

private:
	friend struct Impl;
	Declaration(std::shared_ptr<Impl> impl, pugi::xml_node node)
		: Node(std::move(impl), node) {}
};

class Attribute {
	std::shared_ptr<Impl> impl_;
	pugi::xml_attribute attr_;
	pugi::xml_node parent_;

public:
	Attribute(std::shared_ptr<Impl> impl, pugi::xml_attribute attr, pugi::xml_node parent)
		: impl_(std::move(impl)), attr_(attr), parent_(parent) {}

	std::string Value() const { return attr_.value(); }
	std::string Name() const { return attr_.name(); }

	template<typename T>
	void GetValue(T* out) const {
		detail::parse_value(attr_.value(), out);
	}

	template<typename T>
	void SetValue(const T& value) {
		attr_.set_value(util::to_string(value).c_str());
	}

	template<typename T>
	void GetName(T* out) const {
		detail::parse_value(attr_.name(), out);
	}

	int Row() const;
	int Column() const;
};

class Document : public Node {
public:
	Document();
	explicit Document(std::string name);
	Document(Document&& other) noexcept;
	Document& operator=(Document&& other) noexcept;
	~Document() override;

	Document(const Document&) = delete;
	Document& operator=(const Document&) = delete;

	void Parse(const std::string& contents);
	void LoadFile();
	void LoadFile(const std::string& path);
	void SaveFile(const std::string& path) const;

private:
	explicit Document(std::shared_ptr<Impl> impl);
	void set_owner();
};

template<typename T>
class Iterator {
	std::vector<T*> items_;
	std::size_t index_ = 0;

public:
	Iterator() = default;

	Iterator& begin(Element* parent) {
		if constexpr(std::is_same_v<T, Attribute>) {
			items_ = parent ? parent->attributes() : std::vector<Attribute*>{};
		} else if constexpr(std::is_same_v<T, Element>) {
			items_ = parent ? parent->child_elements() : std::vector<Element*>{};
		} else {
			items_ = parent ? parent->children() : std::vector<Node*>{};
		}
		index_ = 0;
		return *this;
	}

	Iterator end() const {
		Iterator copy = *this;
		copy.index_ = copy.items_.size();
		return copy;
	}

	T* Get() const { return items_[index_]; }
	T* operator->() const { return items_[index_]; }
	T& operator*() const { return *items_[index_]; }

	Iterator& operator++() {
		++index_;
		return *this;
	}

	Iterator operator++(int) {
		Iterator copy = *this;
		++index_;
		return copy;
	}

	bool operator!=(const Iterator& other) const { return index_ != other.index_; }
	bool operator==(const Iterator& other) const { return index_ == other.index_; }
};

class Printer {
	pugi::xml_document doc_;
	std::ostream& stream_;
	std::vector<pugi::xml_node> open_;

	pugi::xml_node current_parent() {
		return open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	}

public:
	Printer(std::string fname, std::ostream& to);
	~Printer();

	Printer(const Printer&) = delete;
	Printer& operator=(const Printer&) = delete;

	void OpenElement(std::string tagName);
	void CloseElement(std::string tagName);
	void PushElement(std::string tagName);
	void PushComment(std::string comment);
	void PushStylesheet(std::string value, std::string href);
	void PushNode(Node* node);

	template<typename T>
	void PushAttribute(std::string attrName, T attrVal) {
		if(open_.empty()) throw std::logic_error("No open element for attribute " + attrName);
		open_.back().append_attribute(attrName.c_str()).set_value(util::to_string(attrVal).c_str());
	}

	template<typename T>
	void PushText(T textVal, bool cdata = false) {
		auto child = current_parent_ptr()->append_child(cdata ? pugi::node_cdata : pugi::node_pcdata);
		child.set_value(util::to_string(textVal).c_str());
	}

	template<typename T>
	void PushElement(std::string tagName, T elemVal, bool cdata = false) {
		OpenElement(tagName);
		PushText(elemVal, cdata);
		CloseElement(tagName);
	}

private:
	pugi::xml_node* current_parent_ptr();
};

template<> inline void Printer::PushAttribute(std::string attrName, bool attrVal) {
	PushAttribute(attrName, attrVal ? "true" : "false");
}

template<> inline void Printer::PushElement(std::string tagName, bool attrVal, bool cdata) {
	PushElement(tagName, attrVal ? "true" : "false", cdata);
}

template<> inline void Printer::PushText(bool textVal, bool cdata) {
	PushText(textVal ? "true" : "false", cdata);
}

// ---------------------------------------------------------------------------
// Implementation
// ---------------------------------------------------------------------------

inline Node* Impl::wrap(const std::shared_ptr<Impl>& self, pugi::xml_node node) const {
	auto key = node.internal_object();
	auto found = nodes.find(key);
	if(found != nodes.end()) return found->second.get();

	std::unique_ptr<Node> wrapper;
	switch(node.type()) {
		case pugi::node_element:
			wrapper = std::unique_ptr<Node>(new Element(self, node));
			break;
		case pugi::node_pcdata:
		case pugi::node_cdata:
			wrapper = std::unique_ptr<Node>(new Text(self, node));
			break;
		case pugi::node_comment:
			wrapper = std::unique_ptr<Node>(new Comment(self, node));
			break;
		case pugi::node_declaration:
			wrapper = std::unique_ptr<Node>(new Declaration(self, node));
			break;
		default:
			wrapper = std::unique_ptr<Node>(new Node(self, node));
			break;
	}
	Node* raw = wrapper.get();
	nodes.emplace(key, std::move(wrapper));
	return raw;
}

inline Attribute* Impl::wrap_attribute(const std::shared_ptr<Impl>& self, pugi::xml_attribute attr, pugi::xml_node parent) const {
	auto key = attr.internal_object();
	auto found = attributes.find(key);
	if(found != attributes.end()) return found->second.get();
	auto wrapper = std::make_unique<Attribute>(self, attr, parent);
	Attribute* raw = wrapper.get();
	attributes.emplace(key, std::move(wrapper));
	return raw;
}

inline void Impl::clear_cache() {
	nodes.clear();
	attributes.clear();
}

inline std::pair<int, int> Impl::row_col(ptrdiff_t offset) const {
	if(offset < 0 || source.empty()) return {0, 0};
	int row = 1, col = 1;
	auto limit = std::min<ptrdiff_t>(offset, static_cast<ptrdiff_t>(source.size()));
	for(ptrdiff_t i = 0; i < limit; ++i) {
		if(source[static_cast<std::size_t>(i)] == '\n') {
			++row;
			col = 1;
		} else {
			++col;
		}
	}
	return {row, col};
}

inline int Node::Type() const {
	switch(node_.type()) {
		case pugi::node_document: return DOCUMENT;
		case pugi::node_element: return ELEMENT;
		case pugi::node_pcdata:
		case pugi::node_cdata: return TEXT;
		case pugi::node_comment: return COMMENT;
		case pugi::node_declaration: return DECLARATION;
		default: return UNKNOWN;
	}
}

inline std::string Node::Value() const {
	if(node_.type() == pugi::node_document) return impl_->name;
	if(node_.type() == pugi::node_element) return node_.name();
	return node_.value();
}

inline int Node::Row() const {
	return impl_->row_col(node_.offset_debug()).first;
}

inline int Node::Column() const {
	return impl_->row_col(node_.offset_debug()).second;
}

inline int Attribute::Row() const {
	return impl_->row_col(parent_.offset_debug()).first;
}

inline int Attribute::Column() const {
	return impl_->row_col(parent_.offset_debug()).second;
}

inline Node* Node::FirstChild(bool throwIfNoChildren) const {
	auto child = node_.first_child();
	if(!child) {
		if(throwIfNoChildren) throw Exception("No children in node " + Value());
		return nullptr;
	}
	return impl_->wrap(impl_, child);
}

inline Node* Node::FirstChild(const std::string& value, bool throwIfNoChildren) const {
	for(auto child = node_.first_child(); child; child = child.next_sibling()) {
		if(child.name() == value) return impl_->wrap(impl_, child);
	}
	if(throwIfNoChildren) throw Exception("No child named " + value + " in node " + Value());
	return nullptr;
}

inline Node* Node::LastChild(bool throwIfNoChildren) const {
	auto child = node_.last_child();
	if(!child) {
		if(throwIfNoChildren) throw Exception("No children in node " + Value());
		return nullptr;
	}
	return impl_->wrap(impl_, child);
}

inline Node* Node::NextSibling(bool throwIfNoSiblings) const {
	auto sibling = node_.next_sibling();
	if(!sibling) {
		if(throwIfNoSiblings) throw Exception("No next sibling for node " + Value());
		return nullptr;
	}
	return impl_->wrap(impl_, sibling);
}

inline Node* Node::NextSibling(const std::string& value, bool throwIfNoSiblings) const {
	for(auto sibling = node_.next_sibling(); sibling; sibling = sibling.next_sibling()) {
		if(sibling.name() == value) return impl_->wrap(impl_, sibling);
	}
	if(throwIfNoSiblings) throw Exception("No next sibling named " + value + " for node " + Value());
	return nullptr;
}

inline Element* Node::FirstChildElement(bool throwIfNoChildren) const {
	for(auto child = node_.first_child(); child; child = child.next_sibling()) {
		if(child.type() == pugi::node_element)
			return static_cast<Element*>(impl_->wrap(impl_, child));
	}
	if(throwIfNoChildren) throw Exception("No child element in node " + Value());
	return nullptr;
}

inline Element* Node::FirstChildElement(const std::string& value, bool throwIfNoChildren) const {
	for(auto child = node_.first_child(); child; child = child.next_sibling()) {
		if(child.type() == pugi::node_element && child.name() == value)
			return static_cast<Element*>(impl_->wrap(impl_, child));
	}
	if(throwIfNoChildren) throw Exception("No child element named " + value + " in node " + Value());
	return nullptr;
}

inline Element* Node::NextSiblingElement(bool throwIfNoSiblings) const {
	for(auto sibling = node_.next_sibling(); sibling; sibling = sibling.next_sibling()) {
		if(sibling.type() == pugi::node_element)
			return static_cast<Element*>(impl_->wrap(impl_, sibling));
	}
	if(throwIfNoSiblings) throw Exception("No next sibling element for node " + Value());
	return nullptr;
}

inline Element* Node::NextSiblingElement(const std::string& value, bool throwIfNoSiblings) const {
	for(auto sibling = node_.next_sibling(); sibling; sibling = sibling.next_sibling()) {
		if(sibling.type() == pugi::node_element && sibling.name() == value)
			return static_cast<Element*>(impl_->wrap(impl_, sibling));
	}
	if(throwIfNoSiblings) throw Exception("No next sibling element named " + value + " for node " + Value());
	return nullptr;
}

inline Document* Node::GetDocument(bool throwIfNoDocument) const {
	if(impl_->owner) return impl_->owner;
	if(throwIfNoDocument) throw Exception("Node is not attached to a document");
	return nullptr;
}

inline Element* Node::ToElement() const {
	auto element = dynamic_cast<Element*>(const_cast<Node*>(this));
	if(!element) throw Exception("Node is not an element");
	return element;
}

inline Text* Node::ToText() const {
	auto text = dynamic_cast<Text*>(const_cast<Node*>(this));
	if(!text) throw Exception("Node is not text");
	return text;
}

inline Comment* Node::ToComment() const {
	auto comment = dynamic_cast<Comment*>(const_cast<Node*>(this));
	if(!comment) throw Exception("Node is not a comment");
	return comment;
}

inline Declaration* Node::ToDeclaration() const {
	auto decl = dynamic_cast<Declaration*>(const_cast<Node*>(this));
	if(!decl) throw Exception("Node is not a declaration");
	return decl;
}

inline pugi::xml_node Node::copy_into(pugi::xml_node parent) const {
	return parent.append_copy(node_);
}

inline Node* Node::InsertEndChild(const Node& addThis) {
	auto appended = addThis.copy_into(node_);
	return impl_->wrap(impl_, appended);
}

inline Node* Node::LinkEndChild(Node* childNode) {
	if(!childNode) throw Exception("Cannot link a null node");
	return InsertEndChild(*childNode);
}

inline Element* Node::AppendElement(const std::string& name) {
	auto child = node_.append_child(name.c_str());
	return static_cast<Element*>(impl_->wrap(impl_, child));
}

inline std::vector<Node*> Node::children() const {
	std::vector<Node*> result;
	for(auto child = node_.first_child(); child; child = child.next_sibling())
		result.push_back(impl_->wrap(impl_, child));
	return result;
}

inline std::vector<Element*> Node::child_elements() const {
	std::vector<Element*> result;
	for(auto child = node_.first_child(); child; child = child.next_sibling()) {
		if(child.type() == pugi::node_element)
			result.push_back(static_cast<Element*>(impl_->wrap(impl_, child)));
	}
	return result;
}

inline Element::Element(const std::string& name)
	: Node(std::make_shared<Impl>(), pugi::xml_node()) {
	node_ = static_cast<pugi::xml_node&>(impl_->doc).append_child(name.c_str());
}

inline bool Element::HasAttribute(const std::string& name) const {
	return static_cast<bool>(node_.attribute(name.c_str()));
}

inline std::string Element::GetAttribute(const std::string& name) const {
	auto attr = node_.attribute(name.c_str());
	if(!attr) throw Exception("Missing attribute " + name + " on element " + Value());
	return attr.value();
}

inline std::string Element::GetText(bool throwIfNotFound) const {
	auto child = node_.first_child();
	if(!child || (child.type() != pugi::node_pcdata && child.type() != pugi::node_cdata)) {
		if(throwIfNotFound) throw Exception("Text does not exist in element " + Value());
		return {};
	}
	std::string text = child.value();
	if(Base::IsWhiteSpaceCondensed() && child.type() == pugi::node_pcdata)
		text = util::condense_whitespace(text);
	return text;
}

inline std::string Element::GetTextOrDefault(const std::string& defaultValue) const {
	auto child = node_.first_child();
	if(!child || (child.type() != pugi::node_pcdata && child.type() != pugi::node_cdata))
		return defaultValue;
	std::string text = child.value();
	if(Base::IsWhiteSpaceCondensed() && child.type() == pugi::node_pcdata)
		text = util::condense_whitespace(text);
	return text;
}

inline std::vector<Attribute*> Element::attributes() const {
	std::vector<Attribute*> result;
	for(auto attr = node_.first_attribute(); attr; attr = attr.next_attribute())
		result.push_back(impl_->wrap_attribute(impl_, attr, node_));
	return result;
}

inline Text::Text(const std::string& text)
	: Node(std::make_shared<Impl>(), pugi::xml_node()) {
	node_ = static_cast<pugi::xml_node&>(impl_->doc).append_child(pugi::node_pcdata);
	node_.set_value(text.c_str());
}

inline pugi::xml_node Text::copy_into(pugi::xml_node parent) const {
	auto child = parent.append_child(cdata_ ? pugi::node_cdata : pugi::node_pcdata);
	child.set_value(node_.value());
	return child;
}

inline Comment::Comment(const std::string& text)
	: Node(std::make_shared<Impl>(), pugi::xml_node()) {
	node_ = static_cast<pugi::xml_node&>(impl_->doc).append_child(pugi::node_comment);
	node_.set_value(text.c_str());
}

inline pugi::xml_node Comment::copy_into(pugi::xml_node parent) const {
	auto child = parent.append_child(pugi::node_comment);
	child.set_value(node_.value());
	return child;
}

inline Declaration::Declaration(const std::string& version, const std::string& encoding, const std::string& standalone)
	: Node(std::make_shared<Impl>(), pugi::xml_node()) {
	node_ = static_cast<pugi::xml_node&>(impl_->doc).append_child(pugi::node_declaration);
	node_.append_attribute("version").set_value(version.c_str());
	node_.append_attribute("encoding").set_value(encoding.c_str());
	node_.append_attribute("standalone").set_value(standalone.c_str());
}

inline pugi::xml_node Declaration::copy_into(pugi::xml_node parent) const {
	return parent.append_copy(node_);
}

inline Document::Document() : Node(std::make_shared<Impl>(), pugi::xml_node()) {
	node_ = impl_->doc;
	set_owner();
}

inline Document::Document(std::string name) : Node(std::make_shared<Impl>(), pugi::xml_node()) {
	impl_->name = std::move(name);
	node_ = impl_->doc;
	set_owner();
}

inline Document::Document(std::shared_ptr<Impl> impl) : Node(std::move(impl), pugi::xml_node()) {
	node_ = impl_->doc;
	set_owner();
}

inline Document::Document(Document&& other) noexcept
	: Node(std::move(other.impl_), other.node_) {
	node_ = impl_->doc;
	set_owner();
}

inline Document& Document::operator=(Document&& other) noexcept {
	if(this != &other) {
		if(impl_ && impl_->owner == this) impl_->owner = nullptr;
		Node::operator=(std::move(other));
		node_ = impl_->doc;
		set_owner();
	}
	return *this;
}

inline Document::~Document() {
	if(impl_ && impl_->owner == this) impl_->owner = nullptr;
}

inline void Document::set_owner() {
	impl_->owner = this;
}

inline void Document::Parse(const std::string& contents) {
	impl_->source = contents;
	impl_->clear_cache();
	auto result = impl_->doc.load_buffer(contents.data(), contents.size(), pugi::parse_full);
	if(!result) {
		throw Exception("XML parse error at offset " + std::to_string(result.offset) + ": " + result.description());
	}
	node_ = impl_->doc;
}

inline void Document::LoadFile() {
	if(impl_->name.empty()) throw Exception("Cannot load an unnamed document");
	LoadFile(impl_->name);
}

inline void Document::LoadFile(const std::string& path) {
	std::ifstream input(path, std::ios::binary);
	if(!input) throw Exception("Could not open XML file: " + path);
	std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	impl_->name = path;
	Parse(contents);
}

inline void Document::SaveFile(const std::string& path) const {
	if(!impl_->doc.save_file(path.c_str(), "  ", pugi::format_default | pugi::format_indent))
		throw Exception("Could not save XML file: " + path);
}

inline Printer::Printer(std::string, std::ostream& to) : stream_(to) {
	auto decl = doc_.append_child(pugi::node_declaration);
	decl.append_attribute("version").set_value("1.0");
	decl.append_attribute("encoding").set_value("UTF-8");
	decl.append_attribute("standalone").set_value("no");
}

inline Printer::~Printer() {
	while(!open_.empty()) open_.pop_back();
	doc_.save(stream_, "  ", pugi::format_default | pugi::format_indent);
}

inline pugi::xml_node* Printer::current_parent_ptr() {
	if(open_.empty()) return static_cast<pugi::xml_node*>(&doc_);
	return &open_.back();
}

inline void Printer::OpenElement(std::string tagName) {
	auto parent = open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	open_.push_back(parent.append_child(tagName.c_str()));
}

inline void Printer::CloseElement(std::string tagName) {
	if(open_.empty()) throw std::out_of_range("No elements left to close!");
	if(open_.back().name() != tagName)
		throw std::logic_error("Mismatched closing tag! (Expected " + std::string(open_.back().name()) + ")");
	open_.pop_back();
}

inline void Printer::PushElement(std::string tagName) {
	auto parent = open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	parent.append_child(tagName.c_str());
}

inline void Printer::PushComment(std::string comment) {
	auto parent = open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	auto child = parent.append_child(pugi::node_comment);
	child.set_value(comment.c_str());
}

inline void Printer::PushStylesheet(std::string value, std::string href) {
	auto parent = open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	auto child = parent.append_child(pugi::node_pi);
	child.set_name("xml-stylesheet");
	child.set_value(("type=\"" + value + "\" href=\"" + href + "\"").c_str());
}

inline void Printer::PushNode(Node* node) {
	if(!node) return;
	auto parent = open_.empty() ? static_cast<pugi::xml_node&>(doc_) : open_.back();
	node->copy_into(parent);
}

inline std::ostream& operator<<(std::ostream& out, const Node& node) {
	node.native().print(out, "", pugi::format_raw);
	return out;
}

} // namespace xml

#endif
