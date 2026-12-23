//
//  indirect_iterator.hpp
//  A small forward iterator that dereferences an iterator of pointers.
//

#ifndef OBOE_INDIRECT_ITERATOR_HPP
#define OBOE_INDIRECT_ITERATOR_HPP

#include <cstddef>
#include <iterator>
#include <type_traits>

template<typename Iterator>
class IndirectIterator {
	Iterator it;
public:
	using iterator_category = std::forward_iterator_tag;
	using value_type = std::remove_reference_t<decltype(**it)>;
	using difference_type = std::ptrdiff_t;
	using pointer = value_type*;
	using reference = value_type&;

	IndirectIterator() = default;
	explicit IndirectIterator(Iterator it) : it(it) {}

	reference operator*() const { return **it; }
	pointer operator->() const { return it->get(); }

	IndirectIterator& operator++() {
		++it;
		return *this;
	}

	IndirectIterator operator++(int) {
		IndirectIterator copy = *this;
		++it;
		return copy;
	}

	friend bool operator==(const IndirectIterator& a, const IndirectIterator& b) {
		return a.it == b.it;
	}

	friend bool operator!=(const IndirectIterator& a, const IndirectIterator& b) {
		return a.it != b.it;
	}

	difference_type operator-(const IndirectIterator& other) const {
		return it - other.it;
	}

	IndirectIterator operator+(difference_type n) const {
		return IndirectIterator(it + n);
	}
};

template<typename Iterator>
IndirectIterator<Iterator> make_indirect_iterator(Iterator it) {
	return IndirectIterator<Iterator>(it);
}

#endif
